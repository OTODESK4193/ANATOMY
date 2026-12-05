#include "SampleTagAnalyzer.h"
#include "AudioFileLoader.h"
#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <cmath>
#include <algorithm>

namespace
{
    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

    inline float clamp01(float x) noexcept
    {
        return (x < 0.0f) ? 0.0f : ((x > 1.0f) ? 1.0f : x);
    }

    inline float smoothstep(float e0, float e1, float x) noexcept
    {
        if (e1 <= e0) return (x >= e1) ? 1.0f : 0.0f;
        const float t = clamp01((x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }

    bool containsAnyKeyword(const juce::String& lowerText, std::initializer_list<const char*> words)
    {
        for (const char* w : words)
            if (lowerText.contains(w)) return true;
        return false;
    }
}

bool SampleTagAnalyzer::analyzeFile(const juce::File& file,
                                    juce::AudioFormatManager& formatManager,
                                    SampleMetadata& outMeta)
{
    if (!file.existsAsFile())
        return false;

    auto reader = AudioFileLoader::openReader(file, formatManager);
    if (reader == nullptr)
        return false;

    const double sr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
    const double fullDurationSec = static_cast<double>(reader->lengthInSamples) / sr;

    // 高速化 & メモリ防御: 最大 4.0 秒分だけデコードして特徴量を抽出
    const juce::int64 maxAnalyzeSamples = static_cast<juce::int64>(std::min(4.0, std::max(0.05, fullDurationSec)) * sr);
    const int samplesToRead = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples, std::max<juce::int64>(64, maxAnalyzeSamples)));

    juce::AudioBuffer<float> buf;
    if (!AudioFileLoader::readBufferSafe(*reader, buf, samplesToRead, 2))
        return false;

    const double actualFullDurationSec = (reader->lengthInSamples <= samplesToRead)
        ? (static_cast<double>(buf.getNumSamples()) / sr)
        : fullDurationSec;

    outMeta.fullPath   = file.getFullPathName();
    outMeta.fileName   = file.getFileName();
    outMeta.folderName = file.getParentDirectory().getFileName();
    outMeta.fileSize   = file.getSize();
    outMeta.modTimeMs  = file.getLastModificationTime().toMilliseconds();

    analyzeBuffer(buf, sr, actualFullDurationSec, outMeta.fullPath, outMeta);
    return true;
}

void SampleTagAnalyzer::analyzeBuffer(const juce::AudioBuffer<float>& monoOrStereo,
                                      double sampleRate,
                                      double fullDurationSec,
                                      const juce::String& filePathHint,
                                      SampleMetadata& outMeta)
{
    const int L = monoOrStereo.getNumSamples();
    const int C = monoOrStereo.getNumChannels();
    const double sr = (sampleRate > 0.0) ? sampleRate : 44100.0;

    outMeta.durationSec = static_cast<float>(std::max(0.0, fullDurationSec));
    outMeta.analyzed = true;

    if (L <= 0 || C <= 0)
    {
        if (!outMeta.userLocked) outMeta.tagMask = SampleTag::Texture;
        return;
    }

    // 1. モノラル化 & 基本統計
    std::vector<float> mono(static_cast<size_t>(L), 0.0f);
    const float* p0 = monoOrStereo.getReadPointer(0);
    const float* p1 = (C > 1) ? monoOrStereo.getReadPointer(1) : p0;

    float maxPeak = 0.0f;
    int peakSample = 0;
    double totalSq = 0.0;
    for (int i = 0; i < L; ++i)
    {
        const float v = 0.5f * (p0[i] + p1[i]);
        mono[static_cast<size_t>(i)] = v;
        const float av = std::abs(v);
        if (av > maxPeak) { maxPeak = av; peakSample = i; }
        totalSq += static_cast<double>(v) * static_cast<double>(v);
    }

    if (maxPeak < 1.0e-5f)
    {
        outMeta.brightness = 0.5f;
        outMeta.lowRatio = 0.0f;
        outMeta.harmonicity = 0.0f;
        if (!outMeta.userLocked) outMeta.tagMask = SampleTag::Texture;
        return;
    }

    // 2. 実効区間 (-36dB 以上) & アタック時間 & クレストファクタ
    const float activeThr = maxPeak * 0.015f;
    int firstActive = 0, lastActive = L - 1;
    for (int i = 0; i < L; ++i)
        if (std::abs(mono[static_cast<size_t>(i)]) >= activeThr) { firstActive = i; break; }
    for (int i = L - 1; i >= 0; --i)
        if (std::abs(mono[static_cast<size_t>(i)]) >= activeThr) { lastActive = i; break; }

    const int activeSamples = std::max(1, lastActive - firstActive + 1);
    const float effDurSec = static_cast<float>(activeSamples) / static_cast<float>(sr);

    double activeSq = 0.0;
    for (int i = firstActive; i <= lastActive; ++i)
        activeSq += static_cast<double>(mono[static_cast<size_t>(i)]) * mono[static_cast<size_t>(i)];
    const float activeRms = std::sqrt(static_cast<float>(activeSq / activeSamples));
    const float crestFactor = maxPeak / (activeRms + 1.0e-6f);

    // 立ち上がり時間 (firstActive から 85% ピーク到達まで)
    int attackReach = peakSample;
    const float atkThr = maxPeak * 0.85f;
    for (int i = firstActive; i <= peakSample; ++i)
    {
        if (std::abs(mono[static_cast<size_t>(i)]) >= atkThr) { attackReach = i; break; }
    }
    const float attackMs = (static_cast<float>(std::max(0, attackReach - firstActive)) / static_cast<float>(sr)) * 1000.0f;
    const float peakPosRatio = static_cast<float>(std::max(0, peakSample - firstActive)) / static_cast<float>(activeSamples);

    // 3. 10ms RMS & 高域差分 RMS -> オンセット密度・ライザー傾向・周期性 (Loop 判定)
    const int hop = std::max(1, static_cast<int>(0.010 * sr));
    const int numRms = std::max(1, L / hop);
    std::vector<float> rms(static_cast<size_t>(numRms), 0.0f);
    std::vector<float> hfRms(static_cast<size_t>(numRms), 0.0f);
    float maxRms = 0.0f, maxHfRms = 0.0f;

    for (int f = 0; f < numRms; ++f)
    {
        const int s0 = f * hop;
        const int s1 = std::min(L, s0 + hop);
        double sq = 0.0, hsq = 0.0;
        for (int s = s0; s < s1; ++s)
        {
            const float v = mono[static_cast<size_t>(s)];
            const float dv = v - ((s > 0) ? mono[static_cast<size_t>(s - 1)] : 0.0f);
            sq += static_cast<double>(v) * v;
            hsq += static_cast<double>(dv) * dv;
        }
        const int n = std::max(1, s1 - s0);
        rms[static_cast<size_t>(f)] = std::sqrt(static_cast<float>(sq / n));
        hfRms[static_cast<size_t>(f)] = std::sqrt(static_cast<float>(hsq / n));
        maxRms = std::max(maxRms, rms[static_cast<size_t>(f)]);
        maxHfRms = std::max(maxHfRms, hfRms[static_cast<size_t>(f)]);
    }

    int onsetCount = 0;
    int lastOnset = -100;
    for (int f = 1; f < numRms; ++f)
    {
        if (f - lastOnset < 6) continue; // 60ms 不応期
        const float rPrev = rms[static_cast<size_t>(f - 1)] + 1.0e-5f;
        const float rCurr = rms[static_cast<size_t>(f)];
        const float hPrev = hfRms[static_cast<size_t>(f - 1)] + 1.0e-5f;
        const float hCurr = hfRms[static_cast<size_t>(f)];
        if ((rCurr > maxRms * 0.14f && rCurr / rPrev > 1.85f) ||
            (hCurr > maxHfRms * 0.18f && hCurr / hPrev > 2.1f))
        {
            ++onsetCount;
            lastOnset = f;
        }
    }
    if (rms[0] > maxRms * 0.25f || hfRms[0] > maxHfRms * 0.35f) ++onsetCount;
    onsetCount = std::max(1, onsetCount);
    const float onsetDensity = static_cast<float>(onsetCount) / std::max(0.30f, effDurSec);

    // 前半 vs 後半エネルギー比 (Riser / Reverse 検出)
    float firstHalfRms = 0.0f, secondHalfRms = 0.0f;
    {
        const int f0 = firstActive / hop;
        const int f1 = std::min(numRms - 1, lastActive / hop);
        const int fMid = (f0 + f1) / 2;
        int c1 = 0, c2 = 0;
        for (int f = f0; f <= fMid; ++f) { firstHalfRms += rms[static_cast<size_t>(f)]; ++c1; }
        for (int f = fMid + 1; f <= f1; ++f) { secondHalfRms += rms[static_cast<size_t>(f)]; ++c2; }
        if (c1 > 0) firstHalfRms /= static_cast<float>(c1);
        if (c2 > 0) secondHalfRms /= static_cast<float>(c2);
    }
    const float riseRatio = secondHalfRms / (firstHalfRms + 1.0e-5f);

    // RMS エンベロープ自己相関によるリズム周期性 (Loop 判定: 0.20s .. 1.25s)
    float beatPeriodicity = 0.0f;
    if (numRms >= 80)
    {
        float mean = 0.0f;
        for (float v : rms) mean += v;
        mean /= static_cast<float>(numRms);

        double var = 0.0;
        for (float v : rms) { const double d = v - mean; var += d * d; }

        if (var > 1.0e-9)
        {
            const int minLag = 20;  // 200ms (300 BPM)
            const int maxLag = std::min(125, numRms / 2);
            for (int lag = minLag; lag <= maxLag; ++lag)
            {
                double corr = 0.0;
                for (int i = 0; i < numRms - lag; ++i)
                    corr += static_cast<double>(rms[static_cast<size_t>(i)] - mean)
                          * static_cast<double>(rms[static_cast<size_t>(i + lag)] - mean);
                const float norm = static_cast<float>(corr / var);
                if (norm > beatPeriodicity) beatPeriodicity = norm;
            }
        }
    }

    // 4. 高速スペクトル解析 (代表最大 16 フレーム, N=1024 FFT -> <1ms)
    constexpr int kFftOrder = 10;
    constexpr int kN = 1 << kFftOrder; // 1024
    constexpr int kBins = (kN >> 1) + 1;
    juce::dsp::FFT fft(kFftOrder);

    static const std::vector<float> hannWin = [] {
        std::vector<float> w(kN);
        for (int m = 0; m < kN; ++m)
            w[static_cast<size_t>(m)] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(m) / static_cast<float>(kN)));
        return w;
    }();

    std::vector<float> fftBuf(static_cast<size_t>(2 * kN), 0.0f);
    std::vector<float> mag(static_cast<size_t>(kBins), 0.0f);

    const int numSpecFrames = juce::jlimit(1, 16, std::max(1, activeSamples / (kN / 2)));
    double lowSum = 0.0, midSum = 0.0, highSum = 0.0;
    double centroidSum = 0.0, flatnessSum = 0.0, harmSum = 0.0;
    float firstCentroid = -1.0f, lastCentroid = -1.0f, maxCentroidDiff = 0.0f;
    float prevCentroid = -1.0f;
    int validSpecFrames = 0;

    for (int f = 0; f < numSpecFrames; ++f)
    {
        const float ratio = (numSpecFrames == 1) ? 0.15f : (static_cast<float>(f) / static_cast<float>(numSpecFrames - 1));
        const int center = firstActive + static_cast<int>(ratio * static_cast<float>(std::max(0, activeSamples - 1)));
        const int s0 = center - (kN >> 1);

        std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
        double fEnergy = 0.0;
        for (int m = 0; m < kN; ++m)
        {
            const int idx = s0 + m;
            const float v = (idx >= 0 && idx < L) ? (mono[static_cast<size_t>(idx)] * hannWin[static_cast<size_t>(m)]) : 0.0f;
            fftBuf[static_cast<size_t>(m)] = v;
            fEnergy += static_cast<double>(v) * v;
        }
        if (fEnergy < static_cast<double>(maxPeak * maxPeak) * 5.0e-4)
            continue;

        fft.performRealOnlyForwardTransform(fftBuf.data(), true);

        double powSum = 0.0, logPowSum = 0.0;
        double fLow = 0.0, fMid = 0.0, fHigh = 0.0;
        double freqNum = 0.0;
        float binMax = 0.0f;

        for (int k = 1; k < kBins; ++k)
        {
            const float r = fftBuf[static_cast<size_t>(2 * k)];
            const float im = (k == kBins - 1) ? 0.0f : fftBuf[static_cast<size_t>(2 * k + 1)];
            const float mVal = std::sqrt(r * r + im * im);
            const double pVal = static_cast<double>(mVal) * mVal;
            mag[static_cast<size_t>(k)] = mVal;
            if (mVal > binMax) binMax = mVal;

            const double freq = (static_cast<double>(k) * sr) / static_cast<double>(kN);
            powSum += pVal;
            logPowSum += std::log(pVal + 1.0e-12);
            freqNum += freq * pVal;

            if (freq < 200.0)       fLow  += pVal;
            else if (freq < 2500.0) fMid  += pVal;
            else                    fHigh += pVal;
        }

        if (powSum < 1.0e-12 || binMax < 1.0e-6f) continue;

        const double arithMean = powSum / static_cast<double>(kBins - 1);
        const double geomMean  = std::exp(logPowSum / static_cast<double>(kBins - 1));
        const float flatness   = clamp01(static_cast<float>(geomMean / (arithMean + 1.0e-12)));
        const float centroidHz = static_cast<float>(freqNum / powSum);

        // ピーク突出度 (Harmonicity: 局所ピークへどれだけエネルギーが集中しているか)
        double peakEnergy = 0.0;
        for (int k = 2; k < kBins - 2; ++k)
        {
            const float v = mag[static_cast<size_t>(k)];
            if (v > mag[static_cast<size_t>(k - 1)] && v >= mag[static_cast<size_t>(k + 1)])
            {
                const float bg = 0.5f * (mag[static_cast<size_t>(k - 2)] + mag[static_cast<size_t>(k + 2)]) + 1.0e-6f;
                if (v > bg * 2.0f)
                {
                    peakEnergy += static_cast<double>(v) * v
                                + static_cast<double>(mag[static_cast<size_t>(k - 1)]) * mag[static_cast<size_t>(k - 1)] * 0.5
                                + static_cast<double>(mag[static_cast<size_t>(k + 1)]) * mag[static_cast<size_t>(k + 1)] * 0.5;
                }
            }
        }
        const float harm = clamp01(static_cast<float>(peakEnergy / powSum));

        lowSum  += fLow / powSum;
        midSum  += fMid / powSum;
        highSum += fHigh / powSum;
        centroidSum += centroidHz;
        flatnessSum += flatness;
        harmSum += harm;

        if (firstCentroid < 0.0f) firstCentroid = centroidHz;
        lastCentroid = centroidHz;
        if (prevCentroid > 0.0f)
            maxCentroidDiff = std::max(maxCentroidDiff, std::abs(std::log2((centroidHz + 20.0f) / (prevCentroid + 20.0f))));
        prevCentroid = centroidHz;
        ++validSpecFrames;
    }

    const float lowRatio   = (validSpecFrames > 0) ? static_cast<float>(lowSum / validSpecFrames) : 0.0f;
    const float midRatio   = (validSpecFrames > 0) ? static_cast<float>(midSum / validSpecFrames) : 0.5f;
    const float highRatio  = (validSpecFrames > 0) ? static_cast<float>(highSum / validSpecFrames) : 0.5f;
    const float centroidHz = (validSpecFrames > 0) ? static_cast<float>(centroidSum / validSpecFrames) : 1000.0f;
    const float flatness   = (validSpecFrames > 0) ? static_cast<float>(flatnessSum / validSpecFrames) : 0.3f;
    const float harmonicity = (validSpecFrames > 0) ? static_cast<float>(harmSum / validSpecFrames) : 0.3f;

    // 明るさ (100Hz -> 0.0, 10000Hz -> 1.0 対数スケール)
    const float brightness = clamp01((std::log10(std::max(100.0f, centroidHz)) - 2.0f) / 2.0f);
    const float totalCentroidSweepOct = (firstCentroid > 0.0f && lastCentroid > 0.0f)
        ? std::abs(std::log2((lastCentroid + 30.0f) / (firstCentroid + 30.0f)))
        : 0.0f;

    outMeta.brightness  = brightness;
    outMeta.lowRatio    = lowRatio;
    outMeta.harmonicity = harmonicity;

    if (outMeta.userLocked)
        return;

    // =========================================================================
    // 5. 7 カテゴリ連続スコア算出 (音響物理主軸 + パス/ファイル名キーワード補助)
    // =========================================================================
    const juce::String hint = filePathHint.toLowerCase();

    // (0) TRANSIENT: 短い/鋭いアタック/高クレスト/クリック・トップ系
    float sTrans = 0.38f * (1.0f - smoothstep(0.06f, 0.28f, effDurSec))
                 + 0.24f * (1.0f - smoothstep(4.0f, 22.0f, attackMs))
                 + 0.22f * smoothstep(2.6f, 6.2f, crestFactor)
                 + 0.16f * (1.0f - smoothstep(0.15f, 0.45f, peakPosRatio));
    if (effDurSec > 0.55f && onsetCount >= 3) sTrans *= 0.45f; // ループを単独Transient誤認しない
    if (riseRatio > 1.35f && effDurSec > 0.35f) sTrans *= 0.35f; // ライザー除外
    if (containsAnyKeyword(hint, { "click", "trans", "attack", "top", "rim", "snap", "tick", "wood", "stick", "clap" }))
        sTrans += 0.24f;

    // (1) TONAL: 明瞭な音程/倍音・低平坦度・持続性
    float sTonal = 0.46f * smoothstep(0.28f, 0.72f, harmonicity)
                 + 0.24f * (1.0f - smoothstep(0.06f, 0.30f, flatness))
                 + 0.20f * smoothstep(0.14f, 0.50f, effDurSec)
                 + 0.10f * (1.0f - smoothstep(0.70f, 0.95f, highRatio));
    if (lowRatio > 0.72f && midRatio < 0.22f) sTonal *= 0.85f; // 純サブは BASS 優先だが副タグ可
    if (containsAnyKeyword(hint, { "tonal", "synth", "pad", "chord", "lead", "pluck", "arp", "keys", "piano", "vocal", "vox", "string", "brass", "melod" }))
        sTonal += 0.24f;

    // (2) BASS / SUB: 低域支配 + 音程感または低重心
    float sBass = 0.58f * smoothstep(0.38f, 0.78f, lowRatio)
                + 0.22f * (1.0f - smoothstep(0.10f, 0.32f, brightness))
                + 0.20f * smoothstep(0.22f, 0.65f, harmonicity);
    if (containsAnyKeyword(hint, { "bass", "sub", "808", "reese", "low", "kick" }))
        sBass += 0.22f;

    // (3) PERC / DRUM: ワンショット減衰型・中〜高域打撃/金属/スナッピー
    float sPerc = 0.32f * (1.0f - smoothstep(0.15f, 0.75f, effDurSec))
                + 0.24f * (1.0f - smoothstep(0.10f, 0.35f, peakPosRatio))
                + 0.24f * smoothstep(0.25f, 0.75f, midRatio + highRatio)
                + 0.20f * smoothstep(0.08f, 0.45f, flatness);
    if (harmonicity > 0.75f && flatness < 0.04f) sPerc *= 0.45f; // 純粋な音程シンセ単音を除外
    if (fullDurationSec > 1.3 && onsetCount >= 4) sPerc *= 0.40f;
    if (containsAnyKeyword(hint, { "perc", "snare", "snr", "hat", "hh", "cym", "crash", "ride", "tom", "shaker", "tamb", "bongo", "conga", "drum", "clap" }))
        sPerc += 0.24f;

    // (4) LOOP: 長尺 + 複数ヒット + リズム周期性
    float sLoop = 0.34f * smoothstep(1.0f, 2.2f, static_cast<float>(fullDurationSec))
                + 0.30f * smoothstep(2.0f, 6.0f, static_cast<float>(onsetCount))
                + 0.22f * smoothstep(0.18f, 0.52f, beatPeriodicity)
                + 0.14f * smoothstep(1.2f, 3.5f, onsetDensity);
    if (fullDurationSec < 0.9) sLoop *= 0.15f;
    if (containsAnyKeyword(hint, { "loop", "bpm", "break", "groove", "drumloop", "top_loop", "toploop", "full_drum" }))
        sLoop += 0.28f;

    // (5) FX / RISER: ライザー包絡・周波数スイープ・非周期長尺変化
    const float riserFeature = smoothstep(0.35f, 0.75f, peakPosRatio) * smoothstep(1.1f, 2.2f, riseRatio);
    const float sweepFeature = smoothstep(0.7f, 2.2f, totalCentroidSweepOct) * smoothstep(0.25f, 0.9f, effDurSec);
    const float fxLongNonLoop = smoothstep(0.65f, 1.8f, effDurSec) * (1.0f - smoothstep(0.22f, 0.45f, beatPeriodicity))
                              * smoothstep(0.25f, 0.9f, maxCentroidDiff);
    float sFx = std::max({ 0.85f * riserFeature, 0.78f * sweepFeature, 0.65f * fxLongNonLoop });
    if (containsAnyKeyword(hint, { "fx", "sfx", "riser", "sweep", "down", "uplifter", "impact", "whoosh", "laser", "zaps", "transition", "reverse", "rev" }))
        sFx += 0.32f;

    // (6) TEXTURE / NOISE: 高スペクトル平坦度 + 持続・低クレスト・音程感なし
    float sTex = 0.44f * smoothstep(0.22f, 0.62f, flatness)
               + 0.26f * smoothstep(0.30f, 1.10f, effDurSec)
               + 0.18f * (1.0f - smoothstep(0.12f, 0.45f, harmonicity))
               + 0.12f * (1.0f - smoothstep(3.2f, 6.5f, crestFactor));
    if (containsAnyKeyword(hint, { "tex", "noise", "foley", "amb", "atmos", "vinyl", "air", "rain", "wind", "field", "drone", "hiss", "static" }))
        sTex += 0.26f;

    // 6. マルチラベルタグ確定 (最高スコアを主タグ、高確度な近接タグを副タグとして最大 2〜3 個付与)
    struct Candidate { uint32_t bit; float score; };
    std::array<Candidate, SampleTag::kNumTags> cands = {{
        { SampleTag::Transient, sTrans },
        { SampleTag::Tonal,     sTonal },
        { SampleTag::Bass,      sBass  },
        { SampleTag::Perc,      sPerc  },
        { SampleTag::Loop,      sLoop  },
        { SampleTag::FX,        sFx    },
        { SampleTag::Texture,   sTex   }
    }};

    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
        return a.score > b.score;
    });

    uint32_t mask = cands[0].bit; // 主タグ保証
    const float bestScore = cands[0].score;

    // 2〜3 位が十分高スコアかつ主タグに近ければ副タグ付与 (最大 2 タグ追加 = 計 3 タグまで)
    for (int i = 1; i <= 2; ++i)
    {
        if (cands[static_cast<size_t>(i)].score >= 0.56f &&
            cands[static_cast<size_t>(i)].score >= bestScore * 0.78f)
        {
            mask |= cands[static_cast<size_t>(i)].bit;
        }
    }

    outMeta.tagMask = mask;
}
