// ==========================================
// File: PitchAnalyzer.cpp
// PicoSampler 移植＋Phase 5 高精度化:
// - DC 除去 & ピーク正規化
// - 適応デシメーション (2x/4x ローパス間引き) による高速・高安定 YIN 解析
// - エネルギー選別 & clarity 重み付き半音クラスタモード集計 (オクターブ飛び・アタックノイズ耐性)
// - 3 段階ファイル名キー検出 (明示 1 桁 / 直結ゼロ埋め / YIN 優先曖昧フォールバック)
// ==========================================
#include "PitchAnalyzer.h"
#include <cmath>
#include <regex>
#include <algorithm>
#include <cctype>
#include <vector>

namespace
{
    int noteAndOctaveToMidi(std::string noteName, int octave, std::string scaleType, bool& outIsMinor)
    {
        outIsMinor = false;
        if (!noteName.empty())
            noteName[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(noteName[0])));
        if (noteName.length() >= 2 && (noteName[1] == 'b' || noteName[1] == 'B'))
        {
            switch (noteName[0])
            {
                case 'D': noteName = "C#"; break;
                case 'E': noteName = "D#"; break;
                case 'G': noteName = "F#"; break;
                case 'A': noteName = "G#"; break;
                case 'B': noteName = "A#"; break;
                default: break;
            }
        }

        static const char* const kNotes[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        for (int i = 0; i < 12; ++i)
        {
            if (noteName == kNotes[i])
            {
                std::transform(scaleType.begin(), scaleType.end(), scaleType.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (scaleType == "m" || scaleType == "min" || scaleType == "minor")
                    outIsMinor = true;
                return (octave + 1) * 12 + i;
            }
        }
        return -1;
    }

    struct PitchCandidate
    {
        float midi    = 60.0f;
        float clarity = 0.0f;
        float weight  = 0.0f;
    };

    // 簡易 [0.25, 0.5, 0.25] ローパスフィルタ + 2 倍間引き
    std::vector<float> downsample2x(const std::vector<float>& src)
    {
        const size_t n = src.size();
        const size_t outN = n / 2;
        std::vector<float> dst(outN, 0.0f);
        for (size_t i = 0; i < outN; ++i)
        {
            const size_t idx = i * 2;
            const float xm1 = (idx > 0) ? src[idx - 1] : src[idx];
            const float x0  = src[idx];
            const float xp1 = (idx + 1 < n) ? src[idx + 1] : x0;
            dst[i] = 0.25f * xm1 + 0.5f * x0 + 0.25f * xp1;
        }
        return dst;
    }
}

PitchAnalyzer::AnalysisResult PitchAnalyzer::analyzeOmni(const juce::AudioBuffer<float>& buffer,
                                                         double sampleRate,
                                                         const juce::String& fileName)
{
    AnalysisResult res;
    if (buffer.getNumSamples() < 128 || sampleRate <= 0.0) return res;

    bool isMinor = false;
    bool hasExplicitOctave = false;
    const int fileKey = parseKeyFromFileNameDetailed(fileName, isMinor, hasExplicitOctave);

    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    // 長大な音源を安全にキャップ (最大 8 秒まで解析して応答を高速化)
    const int capSamples = std::min(numSamples, static_cast<int>(sampleRate * 8.0));
    std::vector<float> mono(static_cast<size_t>(capSamples), 0.0f);
    const float invCh = 1.0f / static_cast<float>(std::max(1, numCh));
    for (int ch = 0; ch < numCh; ++ch)
    {
        const float* r = buffer.getReadPointer(ch);
        for (int i = 0; i < capSamples; ++i)
            mono[static_cast<size_t>(i)] += r[i] * invCh;
    }

    // DC オフセット除去 & ピーク正規化
    double dcSum = 0.0;
    for (int i = 0; i < capSamples; ++i) dcSum += mono[static_cast<size_t>(i)];
    const float dc = static_cast<float>(dcSum / static_cast<double>(capSamples));
    float maxPeak = 0.0f;
    for (int i = 0; i < capSamples; ++i)
    {
        const float v = mono[static_cast<size_t>(i)] - dc;
        mono[static_cast<size_t>(i)] = v;
        maxPeak = std::max(maxPeak, std::abs(v));
    }

    float dspMidi = -1.0f;
    float dspCents = 0.0f;
    float dspConfidence = 0.0f;

    if (maxPeak > 1.0e-5f)
    {
        const float invPeak = 1.0f / maxPeak;
        for (int i = 0; i < capSamples; ++i)
            mono[static_cast<size_t>(i)] *= invPeak;

        // 適応フレーム設計 (短いワンショットでも本体を確実に捉える)
        int frameSize = 0;
        int hopSize   = 0;
        int startOff  = 0;
        if (capSamples >= static_cast<int>(sampleRate * 0.16))
        {
            frameSize = static_cast<int>(sampleRate * 0.12);
            hopSize   = std::max(256, frameSize / 2);
            startOff  = std::min(static_cast<int>(capSamples * 0.03), static_cast<int>(sampleRate * 0.015));
        }
        else if (capSamples >= static_cast<int>(sampleRate * 0.06))
        {
            frameSize = std::max(1024, static_cast<int>(capSamples * 0.65));
            frameSize = std::min(frameSize, capSamples);
            hopSize   = std::max(128, (capSamples - frameSize) / 4);
            startOff  = std::min(static_cast<int>(capSamples * 0.05), std::max(0, capSamples - frameSize));
        }
        else
        {
            frameSize = capSamples;
            hopSize   = capSamples;
            startOff  = 0;
        }

        // フレーム RMS スキャン (最大エネルギー基準でノイズ減衰尾部を除外)
        struct FrameInfo { int pos; float rms; };
        std::vector<FrameInfo> frames;
        float maxRms = 0.0f;
        for (int pos = startOff; pos + frameSize <= capSamples; pos += hopSize)
        {
            double e = 0.0;
            for (int i = 0; i < frameSize; ++i)
            {
                const double s = mono[static_cast<size_t>(pos + i)];
                e += s * s;
            }
            const float rms = static_cast<float>(std::sqrt(e / static_cast<double>(std::max(1, frameSize))));
            frames.push_back({ pos, rms });
            maxRms = std::max(maxRms, rms);
            if (hopSize >= capSamples) break;
        }

        const float minFrameRms = std::max(0.05f, maxRms * 0.25f);
        const float minFreq = std::max(25.0f, static_cast<float>((sampleRate * 2.2) / static_cast<double>(std::max(128, frameSize))));
        const float maxFreq = 2000.0f;

        std::vector<PitchCandidate> candidates;
        double totalFrameWeight = 0.0;

        for (const auto& fi : frames)
        {
            if (fi.rms < minFrameRms) continue;
            float clarity = 0.0f;
            const float hz = analyzePitchYinDetailed(mono.data() + fi.pos, frameSize, sampleRate, minFreq, maxFreq, clarity);
            totalFrameWeight += static_cast<double>(fi.rms);
            if (hz > 0.0f && clarity >= 0.65f)
            {
                float dummyCents = 0.0f;
                const float m = hzToMidiNote(hz, dummyCents);
                candidates.push_back({ m, clarity, clarity * clarity * fi.rms });
            }
        }

        if (!candidates.empty())
        {
            // 半音クラスタモード (±0.45 st) でオクターブ飛び・単発ノイズを外れ値排除
            int bestIdx = 0;
            float bestSumW = -1.0f;
            for (size_t i = 0; i < candidates.size(); ++i)
            {
                float sumW = 0.0f;
                for (size_t j = 0; j < candidates.size(); ++j)
                {
                    if (std::abs(candidates[j].midi - candidates[i].midi) <= 0.45f)
                        sumW += candidates[j].weight;
                }
                if (sumW > bestSumW)
                {
                    bestSumW = sumW;
                    bestIdx = static_cast<int>(i);
                }
            }

            const float centerMidi = candidates[static_cast<size_t>(bestIdx)].midi;
            double wSum = 0.0;
            double mSum = 0.0;
            double cSum = 0.0;
            double rmsInCluster = 0.0;
            int clusterCount = 0;
            for (const auto& c : candidates)
            {
                if (std::abs(c.midi - centerMidi) <= 0.45f)
                {
                    wSum += static_cast<double>(c.weight);
                    mSum += static_cast<double>(c.midi) * static_cast<double>(c.weight);
                    cSum += static_cast<double>(c.clarity) * static_cast<double>(c.weight);
                    rmsInCluster += static_cast<double>(c.weight / std::max(1.0e-5f, c.clarity * c.clarity));
                    ++clusterCount;
                }
            }

            const bool consistentEnough = (frames.size() < 3)
                || (totalFrameWeight <= 1.0e-6)
                || ((rmsInCluster / totalFrameWeight) >= 0.25 && clusterCount >= 1);

            if (wSum > 0.0 && consistentEnough)
            {
                dspMidi = static_cast<float>(mSum / wSum);
                const float avgClarity = static_cast<float>(cSum / wSum);
                const float rounded = std::round(dspMidi);
                dspCents = (dspMidi - rounded) * 100.0f;
                dspConfidence = juce::jlimit(0.50f, 0.99f, 0.55f + 0.42f * avgClarity);
            }
        }
    }

    const int dspKey = (dspMidi >= 0.0f) ? juce::jlimit(0, 127, static_cast<int>(std::round(dspMidi))) : -1;

    // 1. 明示オクターブ付きファイル名 (例: C#3, C#03) を最優先
    if (fileKey >= 0 && hasExplicitOctave)
    {
        res.rootNote = juce::jlimit(0, 127, fileKey);
        res.centsOffset = dspCents;
        res.confidence = 0.98f;
        res.detectedKeyStr = juce::MidiMessage::getMidiNoteName(res.rootNote, true, true, 4);
        res.isMinor = isMinor;
        return res;
    }

    // 2. YIN 実音程解析 (曖昧ファイル名より実音を優先)
    if (dspKey >= 0)
    {
        res.rootNote = dspKey;
        res.centsOffset = dspCents;
        res.confidence = dspConfidence;
        res.detectedKeyStr = juce::MidiMessage::getMidiNoteName(res.rootNote, true, true, 4);
        return res;
    }

    // 3. YIN 失敗時の曖昧キー表記救済 (例: SSF_Clap_C#_03.wav, Pad_Am_120.wav)
    if (fileKey >= 0)
    {
        res.rootNote = juce::jlimit(0, 127, fileKey);
        res.centsOffset = 0.0f;
        res.confidence = 0.65f;
        res.detectedKeyStr = juce::MidiMessage::getMidiNoteName(res.rootNote, true, true, 4);
        res.isMinor = isMinor;
        return res;
    }

    return res;
}

float PitchAnalyzer::analyzePitchYin(const float* samples, int numSamples, double sampleRate, float minFreq, float maxFreq)
{
    float clarity = 0.0f;
    return analyzePitchYinDetailed(samples, numSamples, sampleRate, minFreq, maxFreq, clarity);
}

float PitchAnalyzer::analyzePitchYinDetailed(const float* samples, int numSamples, double sampleRate,
                                             float minFreq, float maxFreq, float& outClarity)
{
    outClarity = 0.0f;
    if (samples == nullptr || numSamples < 64 || sampleRate <= 0.0 || maxFreq <= minFreq)
        return 0.0f;

    // 局所 DC オフセット除去
    double meanSum = 0.0;
    for (int i = 0; i < numSamples; ++i) meanSum += samples[i];
    const float mean = static_cast<float>(meanSum / static_cast<double>(numSamples));

    std::vector<float> work(static_cast<size_t>(numSamples));
    for (int i = 0; i < numSamples; ++i)
        work[static_cast<size_t>(i)] = samples[i] - mean;

    double effSr = sampleRate;
    // 2 倍/4 倍デシメーション (2000Hz 上限に対しナイキスト余裕を確保しつつ高速化 & 高域ノイズ抑圧)
    while (effSr > 32000.0 && work.size() >= 512 && (effSr * 0.25) > static_cast<double>(maxFreq) * 2.5)
    {
        work = downsample2x(work);
        effSr *= 0.5;
    }

    const int n = static_cast<int>(work.size());
    const int maxLag = static_cast<int>(effSr / std::max(10.0f, minFreq));
    const int minLag = std::max(2, static_cast<int>(effSr / std::min(static_cast<float>(effSr) * 0.45f, maxFreq)));
    if (maxLag <= minLag || n <= maxLag + minLag + 2)
        return 0.0f;

    std::vector<float> d(static_cast<size_t>(maxLag + 1), 0.0f);
    const int W = n - maxLag;
    for (int t = 1; t <= maxLag; ++t)
    {
        double sum = 0.0;
        for (int i = 0; i < W; ++i)
        {
            const float delta = work[static_cast<size_t>(i)] - work[static_cast<size_t>(i + t)];
            sum += static_cast<double>(delta) * static_cast<double>(delta);
        }
        d[static_cast<size_t>(t)] = static_cast<float>(sum);
    }

    std::vector<float> dPrime(static_cast<size_t>(maxLag + 1), 1.0f);
    double runningSum = 0.0;
    for (int t = 1; t <= maxLag; ++t)
    {
        runningSum += static_cast<double>(d[static_cast<size_t>(t)]);
        dPrime[static_cast<size_t>(t)] = (runningSum > 1.0e-8)
            ? static_cast<float>((static_cast<double>(d[static_cast<size_t>(t)]) * static_cast<double>(t)) / runningSum)
            : 1.0f;
    }

    constexpr float kPrimaryThr = 0.12f;
    constexpr float kRelaxThr   = 0.26f;
    constexpr float kRejectThr  = 0.35f;

    int tau = -1;
    for (int t = minLag; t < maxLag; ++t)
    {
        if (dPrime[static_cast<size_t>(t)] < kPrimaryThr)
        {
            while (t + 1 < maxLag && dPrime[static_cast<size_t>(t + 1)] < dPrime[static_cast<size_t>(t)])
                ++t;
            tau = t;
            break;
        }
    }

    if (tau < 0)
    {
        for (int t = minLag; t < maxLag; ++t)
        {
            if (dPrime[static_cast<size_t>(t)] < kRelaxThr)
            {
                while (t + 1 < maxLag && dPrime[static_cast<size_t>(t + 1)] < dPrime[static_cast<size_t>(t)])
                    ++t;
                tau = t;
                break;
            }
        }
    }

    if (tau < 0)
    {
        float minVal = 1.0f;
        for (int t = minLag; t < maxLag; ++t)
        {
            if (dPrime[static_cast<size_t>(t)] < minVal)
            {
                minVal = dPrime[static_cast<size_t>(t)];
                tau = t;
            }
        }
        if (minVal > kRejectThr || tau <= 0)
            return 0.0f;
    }

    // 半周期 (1 オクターブ上) の誤ロック軽減: 基本周期の谷が浅い (>0.05) かつ 2*tau が明確に深い場合のみ補正
    const int tau2 = tau * 2;
    if (dPrime[static_cast<size_t>(tau)] > 0.05f && tau2 < maxLag)
    {
        int localBest = tau2;
        for (int k = std::max(minLag, tau2 - 2); k <= std::min(maxLag - 1, tau2 + 2); ++k)
            if (dPrime[static_cast<size_t>(k)] < dPrime[static_cast<size_t>(localBest)])
                localBest = k;
        if (dPrime[static_cast<size_t>(localBest)] < dPrime[static_cast<size_t>(tau)] * 0.65f
            && dPrime[static_cast<size_t>(localBest)] < 0.18f)
        {
            tau = localBest;
        }
    }

    float betterTau = static_cast<float>(tau);
    if (tau > minLag && tau < maxLag - 1)
    {
        const float s0 = dPrime[static_cast<size_t>(tau - 1)];
        const float s1 = dPrime[static_cast<size_t>(tau)];
        const float s2 = dPrime[static_cast<size_t>(tau + 1)];
        const float denom = 2.0f * (s2 - 2.0f * s1 + s0);
        if (std::abs(denom) > 1.0e-6f)
            betterTau += juce::jlimit(-0.5f, 0.5f, (s0 - s2) / denom);
    }

    if (betterTau <= 0.0f) return 0.0f;
    const float hz = static_cast<float>(effSr / static_cast<double>(betterTau));
    if (hz < minFreq * 0.95f || hz > maxFreq * 1.05f)
        return 0.0f;

    outClarity = juce::jlimit(0.0f, 1.0f, 1.0f - dPrime[static_cast<size_t>(tau)]);
    return hz;
}

int PitchAnalyzer::parseKeyFromFileName(const juce::String& fileName, bool& outIsMinor)
{
    bool hasExplicitOctave = false;
    return parseKeyFromFileNameDetailed(fileName, outIsMinor, hasExplicitOctave);
}

int PitchAnalyzer::parseKeyFromFileNameDetailed(const juce::String& fileName, bool& outIsMinor, bool& outHasExplicitOctave)
{
    outIsMinor = false;
    outHasExplicitOctave = false;
    if (fileName.isEmpty()) return -1;

    const std::string str = fileName.toStdString();
    std::smatch match;

    // 1. 最優先: 明示的な 1 桁オクターブ表記 (例: C#3, A-1, D#2m, F#4_Bass)
    static const std::regex octKeyRegex(
        R"((?:^|[\s_\-\(\)\[\]])([A-G][#b]?)(?:_|\-|\s)?(-?\d)(m|maj|min|minor|major)?(?:_|\-|\s|\.|\)|$))",
        std::regex::icase);
    if (std::regex_search(str, match, octKeyRegex))
    {
        const int midi = noteAndOctaveToMidi(match[1].str(), std::stoi(match[2].str()), match[3].str(), outIsMinor);
        if (midi >= 0) { outHasExplicitOctave = true; return midi; }
    }

    // 2. 第 2 優先: 音名に直結したゼロ埋め 2 桁オクターブ (例: Bass_C#03.wav -> C#3)
    static const std::regex zeroPadOctRegex(
        R"((?:^|[\s_\-\(\)\[\]])([A-G][#b]?)(0[0-8])(m|maj|min|minor|major)?(?:_|\-|\s|\.|\)|$))",
        std::regex::icase);
    if (std::regex_search(str, match, zeroPadOctRegex))
    {
        const int midi = noteAndOctaveToMidi(match[1].str(), std::stoi(match[2].str()), match[3].str(), outIsMinor);
        if (midi >= 0) { outHasExplicitOctave = true; return midi; }
    }

    // 3. 第 3 優先 (YIN 失敗時救済): #/b 付き音名または小文字スケール表記付きキー (大文字 icase なし)
    static const std::regex looseKeyRegex(
        R"((?:^|[\s_\-\(\)\[\]])(?:([A-G][#b])|([A-G][#b]?)(min|minor|maj|major|m))(?:([_\-\s]+)(0?[0-7]))?(?:_|\-|\s|\.|\)|$))");
    if (std::regex_search(str, match, looseKeyRegex))
    {
        const std::string noteName  = match[1].matched ? match[1].str() : match[2].str();
        const std::string scaleType = match[3].matched ? match[3].str() : std::string();
        int octave = 3;
        if (match[5].matched)
        {
            const int parsed = std::stoi(match[5].str());
            octave = (parsed >= 1 && parsed <= 6) ? parsed : 3;
        }
        const int midi = noteAndOctaveToMidi(noteName, octave, scaleType, outIsMinor);
        if (midi >= 0) { outHasExplicitOctave = false; return midi; }
    }
    return -1;
}

float PitchAnalyzer::hzToMidiNote(float hz, float& outCents) noexcept
{
    if (hz <= 0.0f) { outCents = 0.0f; return 60.0f; }
    const float note = 69.0f + 12.0f * std::log2(hz / 440.0f);
    const float rounded = std::round(note);
    outCents = (note - rounded) * 100.0f;
    return note;
}
