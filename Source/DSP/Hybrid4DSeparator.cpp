#include "Hybrid4DSeparator.h"
#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>
#include <numeric>

namespace
{
    constexpr float kEps = 1.0e-9f;
    constexpr float kPi = juce::MathConstants<float>::pi;
    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;

    inline float wrapPhase(float angle) noexcept
    {
        return std::remainder(angle, kTwoPi);
    }

    inline float clamp01(float x) noexcept
    {
        return (x < 0.0f) ? 0.0f : ((x > 1.0f) ? 1.0f : x);
    }

    inline float smoothstep(float edge0, float edge1, float x) noexcept
    {
        if (edge1 <= edge0) return (x >= edge1) ? 1.0f : 0.0f;
        const float t = clamp01((x - edge0) / (edge1 - edge0));
        return t * t * (3.0f - 2.0f * t);
    }

    inline bool shouldAbort(juce::Thread* thread) noexcept
    {
        return thread != nullptr && thread->threadShouldExit();
    }

    // --------------------------------------------------------------------------
    // 2D 平滑化 (分離可能 1D [0.25, 0.5, 0.25] x 2方向) — O(T*K) 超高速
    // --------------------------------------------------------------------------
    void smooth2D_3x3(const std::vector<float>& src, std::vector<float>& dst,
                      std::vector<float>& scratch, int T, int K)
    {
        const size_t total = static_cast<size_t>(T) * static_cast<size_t>(K);
        scratch.resize(total);
        dst.resize(total);

        // 周波数方向 (k)
        for (int t = 0; t < T; ++t)
        {
            const float* row = src.data() + static_cast<size_t>(t) * K;
            float* out = scratch.data() + static_cast<size_t>(t) * K;
            if (K == 1)
            {
                out[0] = row[0];
                continue;
            }
            out[0] = 0.75f * row[0] + 0.25f * row[1];
            for (int k = 1; k < K - 1; ++k)
                out[k] = 0.25f * row[k - 1] + 0.5f * row[k] + 0.25f * row[k + 1];
            out[K - 1] = 0.25f * row[K - 2] + 0.75f * row[K - 1];
        }

        // 時間方向 (t)
        for (int t = 0; t < T; ++t)
        {
            const int tm1 = std::max(0, t - 1);
            const int tp1 = std::min(T - 1, t + 1);
            const float* r0 = scratch.data() + static_cast<size_t>(tm1) * K;
            const float* r1 = scratch.data() + static_cast<size_t>(t) * K;
            const float* r2 = scratch.data() + static_cast<size_t>(tp1) * K;
            float* out = dst.data() + static_cast<size_t>(t) * K;
            for (int k = 0; k < K; ++k)
                out[k] = 0.25f * r0[k] + 0.5f * r1[k] + 0.25f * r2[k];
        }
    }

    // --------------------------------------------------------------------------
    // ゼロ位相 (fftshift 済み) WOLA-STFT データ構造
    // --------------------------------------------------------------------------
    struct StftData
    {
        int fftOrder = 10;
        int fftSize = 1024;
        int hopSize = 128;
        int numBins = 513;
        int numFrames = 0;
        int numChannels = 1;
        int numSamples = 0;

        // ch ごとに [T * K] で実部・虚部・振幅・位相・対数圧縮振幅を保持
        std::vector<float> re[2];
        std::vector<float> im[2];
        std::vector<float> mag[2];
        std::vector<float> phase[2];
        std::vector<float> logMag[2];
        std::vector<float> frameMaxMag[2];
        std::vector<float> windowSqrt;
    };

    void computeZeroPhaseStft(const juce::AudioBuffer<float>& input,
                              int fftOrder,
                              int overlapFactor, // 8 (87.5%) or 4 (75%)
                              StftData& out,
                              juce::Thread* callingThread)
    {
        const int N = 1 << fftOrder;
        const int halfN = N >> 1;
        const int H = std::max(1, N / overlapFactor);
        const int K = halfN + 1;
        const int L = input.getNumSamples();
        const int C = std::min(2, input.getNumChannels());

        // start_t = t*H - (N - H) が L 未満である全フレーム → [0 .. L-1] で厳密 COLA
        const int numFrames = (L + (N - H) + H - 1) / H;

        out.fftOrder = fftOrder;
        out.fftSize = N;
        out.hopSize = H;
        out.numBins = K;
        out.numFrames = numFrames;
        out.numChannels = C;
        out.numSamples = L;

        out.windowSqrt.resize(static_cast<size_t>(N));
        for (int m = 0; m < N; ++m)
        {
            const float hann = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(m) / static_cast<float>(N)));
            out.windowSqrt[static_cast<size_t>(m)] = std::sqrt(std::max(0.0f, hann));
        }

        const size_t total = static_cast<size_t>(numFrames) * static_cast<size_t>(K);
        for (int ch = 0; ch < C; ++ch)
        {
            out.re[ch].assign(total, 0.0f);
            out.im[ch].assign(total, 0.0f);
            out.mag[ch].assign(total, 0.0f);
            out.phase[ch].assign(total, 0.0f);
            out.logMag[ch].assign(total, 0.0f);
            out.frameMaxMag[ch].assign(static_cast<size_t>(numFrames), 0.0f);
        }

        juce::dsp::FFT fft(fftOrder);
        std::vector<float> fftBuf(static_cast<size_t>(2 * N), 0.0f);
        constexpr float kGamma = 12.0f;

        for (int ch = 0; ch < C; ++ch)
        {
            const float* src = input.getReadPointer(ch);
            for (int t = 0; t < numFrames; ++t)
            {
                if ((t & 0x3F) == 0 && shouldAbort(callingThread))
                    return;

                std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
                const int start = t * H - (N - H);

                // ゼロ位相 fftshift: フレーム後半 [N/2 .. N-1] -> [0 .. N/2-1], 前半 [0 .. N/2-1] -> [N/2 .. N-1]
                for (int m = 0; m < halfN; ++m)
                {
                    const int idxHi = start + halfN + m;
                    if (idxHi >= 0 && idxHi < L)
                        fftBuf[static_cast<size_t>(m)] = src[idxHi] * out.windowSqrt[static_cast<size_t>(halfN + m)];

                    const int idxLo = start + m;
                    if (idxLo >= 0 && idxLo < L)
                        fftBuf[static_cast<size_t>(halfN + m)] = src[idxLo] * out.windowSqrt[static_cast<size_t>(m)];
                }

                fft.performRealOnlyForwardTransform(fftBuf.data(), true);

                const size_t rowOffset = static_cast<size_t>(t) * static_cast<size_t>(K);
                float fMax = 0.0f;

                for (int k = 0; k < K; ++k)
                {
                    const float r = fftBuf[static_cast<size_t>(2 * k)];
                    const float i = (k == 0 || k == halfN) ? 0.0f : fftBuf[static_cast<size_t>(2 * k + 1)];
                    const float mVal = std::sqrt(r * r + i * i);

                    const size_t idx = rowOffset + static_cast<size_t>(k);
                    out.re[ch][idx]     = r;
                    out.im[ch][idx]     = i;
                    out.mag[ch][idx]    = mVal;
                    out.phase[ch][idx]  = std::atan2(i, r);
                    out.logMag[ch][idx] = std::log1p(kGamma * mVal);

                    if (mVal > fMax) fMax = mVal;
                }
                out.frameMaxMag[ch][static_cast<size_t>(t)] = fMax;
            }
        }
    }

    void synthesizeZeroPhaseIstft(const StftData& stft,
                                  const std::vector<float> mask[2],
                                  juce::AudioBuffer<float>& output,
                                  juce::Thread* callingThread)
    {
        const int N = stft.fftSize;
        const int halfN = N >> 1;
        const int H = stft.hopSize;
        const int K = stft.numBins;
        const int T = stft.numFrames;
        const int C = stft.numChannels;
        const int L = stft.numSamples;

        output.setSize(C, L, false, false, true);
        output.clear();

        if (L <= 0 || C <= 0 || T <= 0) return;

        juce::dsp::FFT fft(stft.fftOrder);
        std::vector<float> fftBuf(static_cast<size_t>(2 * N), 0.0f);
        // WOLA COLA 正規化係数: sum(w_a * w_s) = sum(Hann) = N / (2*H) -> scale = 2*H / N
        const float olaScale = (2.0f * static_cast<float>(H)) / static_cast<float>(N);

        for (int ch = 0; ch < C; ++ch)
        {
            float* dst = output.getWritePointer(ch);
            for (int t = 0; t < T; ++t)
            {
                if ((t & 0x3F) == 0 && shouldAbort(callingThread))
                    return;

                std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
                const size_t rowOffset = static_cast<size_t>(t) * static_cast<size_t>(K);

                for (int k = 0; k < K; ++k)
                {
                    const size_t idx = rowOffset + static_cast<size_t>(k);
                    const float m = mask[ch][idx];
                    fftBuf[static_cast<size_t>(2 * k)]     = stft.re[ch][idx] * m;
                    fftBuf[static_cast<size_t>(2 * k + 1)] = (k == 0 || k == halfN) ? 0.0f : (stft.im[ch][idx] * m);
                }

                fft.performRealOnlyInverseTransform(fftBuf.data());

                const int start = t * H - (N - H);
                // 逆 ifftshift: [N/2 .. N-1] -> 前半 m=0..N/2-1, [0 .. N/2-1] -> 後半 m=N/2..N-1
                for (int m = 0; m < halfN; ++m)
                {
                    const int idxLo = start + m;
                    if (idxLo >= 0 && idxLo < L)
                        dst[idxLo] += fftBuf[static_cast<size_t>(halfN + m)] * stft.windowSqrt[static_cast<size_t>(m)] * olaScale;

                    const int idxHi = start + halfN + m;
                    if (idxHi >= 0 && idxHi < L)
                        dst[idxHi] += fftBuf[static_cast<size_t>(m)] * stft.windowSqrt[static_cast<size_t>(halfN + m)] * olaScale;
                }
            }
        }
    }

    // --------------------------------------------------------------------------
    // Stage 0: 全体事前スキャン（One-Shot / Polyphonic / Pitch-Sweep 連続スコア）
    // --------------------------------------------------------------------------
    SeparationProfile analyzeGlobalProfile(const juce::AudioBuffer<float>& input,
                                           double sampleRate,
                                           juce::Thread* callingThread)
    {
        SeparationProfile prof;
        const int L = input.getNumSamples();
        const int C = input.getNumChannels();
        if (L <= 0 || C <= 0 || sampleRate <= 0.0)
            return prof;

        // モノラルミックス
        std::vector<float> mono(static_cast<size_t>(L), 0.0f);
        const float* c0 = input.getReadPointer(0);
        const float* c1 = (C > 1) ? input.getReadPointer(1) : c0;
        float maxPeak = 0.0f;
        int peakSample = 0;
        for (int i = 0; i < L; ++i)
        {
            const float v = 0.5f * (c0[i] + c1[i]);
            mono[static_cast<size_t>(i)] = v;
            const float av = std::abs(v);
            if (av > maxPeak) { maxPeak = av; peakSample = i; }
        }

        if (maxPeak < 1.0e-5f)
        {
            prof.valid = true;
            return prof;
        }

        // 1. One-Shot 度 P_one: 実効長 (-40dB以上), オンセット密度, 単調減衰度
        const float activeThr = maxPeak * 0.01f; // -40 dB
        int firstActive = 0, lastActive = L - 1;
        for (int i = 0; i < L; ++i)
            if (std::abs(mono[static_cast<size_t>(i)]) >= activeThr) { firstActive = i; break; }
        for (int i = L - 1; i >= 0; --i)
            if (std::abs(mono[static_cast<size_t>(i)]) >= activeThr) { lastActive = i; break; }

        const double effLenSec = std::max(0.02, static_cast<double>(std::max(1, lastActive - firstActive)) / sampleRate);

        // 10ms RMS + 1次高域差分 RMS でオンセット数 & 単調減衰評価 (大音量パッド下のヒットも精密検出)
        const int rmsHop = std::max(1, static_cast<int>(0.010 * sampleRate));
        const int numRms = std::max(1, L / rmsHop);
        std::vector<float> rms(static_cast<size_t>(numRms), 0.0f);
        std::vector<float> hfRms(static_cast<size_t>(numRms), 0.0f);
        float maxRms = 0.0f;
        float maxHfRms = 0.0f;
        int peakRmsIdx = 0;
        for (int f = 0; f < numRms; ++f)
        {
            double sumSq = 0.0;
            double hfSumSq = 0.0;
            const int s0 = f * rmsHop;
            const int s1 = std::min(L, s0 + rmsHop);
            for (int s = s0; s < s1; ++s)
            {
                const float v = mono[static_cast<size_t>(s)];
                const float vp = (s > 0) ? mono[static_cast<size_t>(s - 1)] : 0.0f;
                const float dv = v - vp;
                sumSq += static_cast<double>(v) * static_cast<double>(v);
                hfSumSq += static_cast<double>(dv) * static_cast<double>(dv);
            }
            const int cnt = std::max(1, s1 - s0);
            const float val = std::sqrt(static_cast<float>(sumSq / cnt));
            const float hfVal = std::sqrt(static_cast<float>(hfSumSq / cnt));
            rms[static_cast<size_t>(f)] = val;
            hfRms[static_cast<size_t>(f)] = hfVal;
            if (val > maxRms) { maxRms = val; peakRmsIdx = f; }
            if (hfVal > maxHfRms) { maxHfRms = hfVal; }
        }

        int onsetCount = 0;
        int lastOnsetFrame = -100;
        const int minOnsetGapFrames = 6; // 60ms
        for (int f = 1; f < numRms; ++f)
        {
            if (f - lastOnsetFrame < minOnsetGapFrames) continue;
            const float prev = rms[static_cast<size_t>(f - 1)] + 1.0e-5f;
            const float curr = rms[static_cast<size_t>(f)];
            const float hfPrev = hfRms[static_cast<size_t>(f - 1)] + 1.0e-5f;
            const float hfCurr = hfRms[static_cast<size_t>(f)];

            const bool fullHit = (curr > maxRms * 0.12f && (curr / prev) > 1.85f);
            const bool hfHit   = (hfCurr > maxHfRms * 0.16f && (hfCurr / hfPrev) > 2.1f);
            if (fullHit || hfHit)
            {
                ++onsetCount;
                lastOnsetFrame = f;
            }
        }
        // 先頭フレーム自体がオンセットの場合をカウント
        if (rms[0] > maxRms * 0.25f || hfRms[0] > maxHfRms * 0.35f) ++onsetCount;
        onsetCount = std::max(1, onsetCount);

        const double onsetDensity = static_cast<double>(onsetCount) / std::max(0.35, effLenSec);
        int decaySteps = 0, totalPostPeak = 0;
        for (int f = peakRmsIdx + 1; f < numRms; ++f)
        {
            if (rms[static_cast<size_t>(f)] < maxRms * 0.015f) break;
            ++totalPostPeak;
            if (rms[static_cast<size_t>(f)] <= rms[static_cast<size_t>(f - 1)] * 1.08f)
                ++decaySteps;
        }
        const float monoDecay = (totalPostPeak > 2)
            ? (static_cast<float>(decaySteps) / static_cast<float>(totalPostPeak))
            : 0.85f;

        const float shortScore   = 1.0f - smoothstep(0.6f, 2.4f, static_cast<float>(effLenSec));
        const float sparseScore  = 1.0f - smoothstep(1.1f, 3.2f, static_cast<float>(onsetDensity));
        const float hitScore     = (onsetCount <= 2) ? 1.0f : (1.0f - smoothstep(2.0f, 5.0f, static_cast<float>(onsetCount)));
        prof.oneShotScore = clamp01(0.30f * shortScore + 0.30f * sparseScore + 0.28f * hitScore + 0.12f * monoDecay);

        // 2. Polyphonic 度 P_poly & 3. Pitch-Sweep 度 P_swp (2048 FFT 高速スキャン)
        const int scanOrder = (sampleRate > 64000.0) ? 12 : 11; // 2048 @ 48kHz
        const int N = 1 << scanOrder;
        const int K = (N >> 1) + 1;
        const int H = N / 4;
        juce::dsp::FFT fft(scanOrder);
        std::vector<float> win(static_cast<size_t>(N));
        for (int m = 0; m < N; ++m)
            win[static_cast<size_t>(m)] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(m) / static_cast<float>(N)));

        std::vector<float> buf(static_cast<size_t>(2 * N), 0.0f);
        std::vector<float> mag(static_cast<size_t>(K), 0.0f);

        const int maxFramesToScan = 160;
        const int totalFrames = std::max(1, (L - N) / H + 1);
        const int frameStride = std::max(1, totalFrames / maxFramesToScan);

        double peakCountSum = 0.0;
        double entropySum = 0.0;
        int validFrames = 0;

        for (int f = 0; f < totalFrames; f += frameStride)
        {
            if (shouldAbort(callingThread)) return prof;
            const int start = f * H;
            std::fill(buf.begin(), buf.end(), 0.0f);
            double frameEnergy = 0.0;
            for (int m = 0; m < N; ++m)
            {
                const int idx = start + m;
                const float s = (idx < L) ? mono[static_cast<size_t>(idx)] * win[static_cast<size_t>(m)] : 0.0f;
                buf[static_cast<size_t>(m)] = s;
                frameEnergy += static_cast<double>(s) * static_cast<double>(s);
            }
            if (frameEnergy < static_cast<double>(maxPeak * maxPeak) * 1.0e-3)
                continue;

            fft.performRealOnlyForwardTransform(buf.data(), true);
            float fMax = 0.0f;
            double pSum = 0.0;
            for (int k = 0; k < K; ++k)
            {
                const float r = buf[static_cast<size_t>(2 * k)];
                const float im = (k == 0 || k == K - 1) ? 0.0f : buf[static_cast<size_t>(2 * k + 1)];
                const float mVal = std::sqrt(r * r + im * im);
                mag[static_cast<size_t>(k)] = mVal;
                if (mVal > fMax) fMax = mVal;
                pSum += static_cast<double>(mVal * mVal);
            }
            if (fMax < 1.0e-6f || pSum < 1.0e-12) continue;

            // 同時スペクトルピーク数 (50Hz..8000Hz で周辺より突出)
            const int kMin = std::max(2, static_cast<int>(50.0 * N / sampleRate));
            const int kMax = std::min(K - 3, static_cast<int>(8000.0 * N / sampleRate));
            int peaks = 0;
            const float peakFloor = fMax * 0.035f;
            for (int k = kMin; k <= kMax; ++k)
            {
                const float v = mag[static_cast<size_t>(k)];
                if (v < peakFloor) continue;
                if (v > mag[static_cast<size_t>(k - 1)] && v >= mag[static_cast<size_t>(k + 1)])
                {
                    const float bg = 0.5f * (mag[static_cast<size_t>(k - 2)] + mag[static_cast<size_t>(k + 2)]) + 1.0e-6f;
                    if (v > bg * 1.65f) ++peaks;
                }
            }

            // 正規化スペクトルエントロピー (調和的な複雑度の評価)
            double ent = 0.0;
            for (int k = kMin; k <= kMax; ++k)
            {
                const double p = (static_cast<double>(mag[static_cast<size_t>(k)]) * mag[static_cast<size_t>(k)]) / pSum;
                if (p > 1.0e-12) ent -= p * std::log(p);
            }
            const double normEnt = ent / std::max(1.0, std::log(static_cast<double>(kMax - kMin + 1)));

            peakCountSum += static_cast<double>(peaks);
            entropySum += normEnt;
            ++validFrames;
        }

        if (validFrames > 0)
        {
            const float avgPeaks = static_cast<float>(peakCountSum / validFrames);
            const float avgEnt   = static_cast<float>(entropySum / validFrames);
            // 同時ピーク数 (単音は 1~3, 和音/ミックスは 7~20+) × 過度な白色ノイズ除外
            const float peakScore = smoothstep(3.5f, 12.0f, avgPeaks);
            const float entMod    = 1.0f - smoothstep(0.80f, 0.95f, avgEnt);
            prof.polyphonicScore  = clamp01(peakScore * (0.35f + 0.65f * entMod));
        }

        // 3. Pitch-Sweep 度 P_swp: 主要ピーク直後 (5ms..80ms) の 30Hz..350Hz 瞬時主周波数下降追跡
        {
            const int swpOrder = (sampleRate > 64000.0) ? 11 : 10; // 1024 @ 48kHz (~21ms)
            const int Ns = 1 << swpOrder;
            const int Ks = (Ns >> 1) + 1;
            juce::dsp::FFT swpFft(swpOrder);
            std::vector<float> swpWin(static_cast<size_t>(Ns));
            for (int m = 0; m < Ns; ++m)
                swpWin[static_cast<size_t>(m)] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(m) / static_cast<float>(Ns)));
            std::vector<float> swpBuf(static_cast<size_t>(2 * Ns), 0.0f);

            const int kLo = std::max(1, static_cast<int>(std::floor(30.0 * Ns / sampleRate)));
            const int kHi = std::min(Ks - 2, static_cast<int>(std::ceil(380.0 * Ns / sampleRate)));

            const double tMsPoints[6] = { 5.0, 14.0, 26.0, 42.0, 60.0, 80.0 };
            float freqs[6] = { 0.0f };
            float energies[6] = { 0.0f };
            int validPts = 0;

            for (int p = 0; p < 6; ++p)
            {
                const int center = peakSample + static_cast<int>((tMsPoints[p] / 1000.0) * sampleRate);
                if (center >= L) break;

                std::fill(swpBuf.begin(), swpBuf.end(), 0.0f);
                const int s0 = center - (Ns >> 1);
                for (int m = 0; m < Ns; ++m)
                {
                    const int idx = s0 + m;
                    if (idx >= 0 && idx < L)
                        swpBuf[static_cast<size_t>(m)] = mono[static_cast<size_t>(idx)] * swpWin[static_cast<size_t>(m)];
                }
                swpFft.performRealOnlyForwardTransform(swpBuf.data(), true);

                // 低域重心周波数（エネルギー2乗重みでピーク追従）
                double num = 0.0, den = 0.0;
                for (int k = kLo; k <= kHi; ++k)
                {
                    const float r = swpBuf[static_cast<size_t>(2 * k)];
                    const float im = swpBuf[static_cast<size_t>(2 * k + 1)];
                    const double e = static_cast<double>(r * r + im * im);
                    const double w = e * e; // 強い基音ピークを鮮明に追う
                    const double fk = (static_cast<double>(k) * sampleRate) / static_cast<double>(Ns);
                    num += fk * w;
                    den += w;
                }
                if (den > 1.0e-12)
                {
                    freqs[validPts] = static_cast<float>(num / den);
                    energies[validPts] = static_cast<float>(std::sqrt(den));
                    ++validPts;
                }
            }

            if (validPts >= 3 && freqs[0] > 55.0f)
            {
                // 初期 (5~14ms) から後半 (42~80ms) へのオクターブ下降量
                const float fStart = freqs[0];
                float fMinLater = fStart;
                int monoDown = 0;
                for (int p = 1; p < validPts; ++p)
                {
                    if (freqs[p] < fMinLater) fMinLater = freqs[p];
                    if (freqs[p] <= freqs[p - 1] * 1.03f) ++monoDown;
                }
                const float dropOctaves = std::log2(std::max(1.0f, fStart / std::max(25.0f, fMinLater)));
                const float consistency = static_cast<float>(monoDown) / static_cast<float>(validPts - 1);
                // 0.35 オクターブ以上の明瞭な下降（例 140Hz->100Hz 以上、キックは 1.0~2.0 oct）で高スコア
                prof.pitchSweepScore = clamp01(smoothstep(0.25f, 1.15f, dropOctaves) * (0.4f + 0.6f * consistency));
            }
        }

        prof.valid = true;
        return prof;
    }

    // --------------------------------------------------------------------------
    // Stage 2 & 3: 単一スケールでの 4軸特徴量抽出 + ノイズ動的帰属
    //              + ステレオコヒーレンス適応 + Wiener ソフトマスク生成
    // --------------------------------------------------------------------------
    enum class PassRole
    {
        Pass1_LongTonal,     // 高信頼度な定常持続倍音のみを先行抽出
        Pass2_MidBody,       // ピッチスイープ・胴鳴り・中速 Tonal を抽出
        Pass3_ShortAttack,   // 高時間分解能で衝撃 Transient を抽出
        Pass4_SpikeRescue,   // Tonal 合計から漏れ出た鋭いスパイクだけ救出
        Pass4_RingCleanup    // Transient から漏れ出た狭帯域リンギングだけ返却
    };

    void compute4DAxisMasks(const StftData& stft,
                            double sampleRate,
                            const SeparationParams& params,
                            const SeparationProfile& prof,
                            PassRole role,
                            std::vector<float> outMaskP[2], // Transient マスク (0..1)
                            std::vector<float>* outBroadbandOnsetFrames, // Optional (Pass 3 用)
                            juce::Thread* callingThread)
    {
        const int T = stft.numFrames;
        const int K = stft.numBins;
        const int C = stft.numChannels;
        const size_t total = static_cast<size_t>(T) * static_cast<size_t>(K);

        for (int ch = 0; ch < C; ++ch)
            outMaskP[ch].assign(total, 0.0f);

        if (T <= 0 || K <= 0 || C <= 0) return;

        // 周波数テーブルと ERB 16バンド割当
        constexpr int kNumErbBands = 16;
        std::vector<float> binFreqHz(static_cast<size_t>(K));
        std::vector<int> binToErb(static_cast<size_t>(K));
        const float maxErb = 21.4f * std::log10(1.0f + 0.00437f * static_cast<float>(sampleRate * 0.5));

        for (int k = 0; k < K; ++k)
        {
            const float f = static_cast<float>((static_cast<double>(k) * sampleRate) / static_cast<double>(stft.fftSize));
            binFreqHz[static_cast<size_t>(k)] = f;
            const float erb = 21.4f * std::log10(1.0f + 0.00437f * f);
            const int band = juce::jlimit(0, kNumErbBands - 1, static_cast<int>((erb / std::max(1.0f, maxErb)) * kNumErbBands));
            binToErb[static_cast<size_t>(k)] = band;
        }

        // フレーム時間ステップ (秒)
        const double frameSec = static_cast<double>(stft.hopSize) / sampleRate;
        const int deltaFast = std::max(1, static_cast<int>(std::round(0.003 / frameSec))); // ~3ms
        const int deltaSlow = std::max(2, static_cast<int>(std::round(0.025 / frameSec))); // ~25ms

        // パラメータ展開
        const float splitMul = std::pow(2.0f, params.splitBalance * 2.0f); // 0.25x .. 4.0x
        const float wienerExp = 1.0f + params.focusSharpness * 4.5f;       // 1.0 .. 5.5
        const float noiseOffset = 0.85f * params.noiseBias;                // -0.85 .. +0.85

        // スクラッチ配列（チャンネル間で再利用）
        std::vector<float> jttRaw(total), jkkRaw(total), jtkRaw(total);
        std::vector<float> jtt(total), jkk(total), jtk(total), scratch(total);
        std::vector<float> deltaL(total);
        std::vector<float> wSync(static_cast<size_t>(T), 0.0f);
        std::vector<float> localMask(total);

        if (outBroadbandOnsetFrames != nullptr)
            outBroadbandOnsetFrames->assign(static_cast<size_t>(T), 0.0f);

        for (int ch = 0; ch < C; ++ch)
        {
            if (shouldAbort(callingThread)) return;

            const auto& Y   = stft.logMag[ch];
            const auto& mag = stft.mag[ch];
            const auto& phi = stft.phase[ch];
            const auto& fMax = stft.frameMaxMag[ch];

            // ==================================================================
            // 軸1: 2D 構造テンソル (Y_t, Y_k の勾配 -> 3x3 ガウス平滑)
            // ==================================================================
            for (int t = 0; t < T; ++t)
            {
                const int tm1 = std::max(0, t - 1);
                const int tp1 = std::min(T - 1, t + 1);
                const size_t r0 = static_cast<size_t>(tm1) * K;
                const size_t r1 = static_cast<size_t>(t) * K;
                const size_t r2 = static_cast<size_t>(tp1) * K;

                for (int k = 0; k < K; ++k)
                {
                    const int km1 = std::max(0, k - 1);
                    const int kp1 = std::min(K - 1, k + 1);
                    const float yt = 0.5f * (Y[r2 + k] - Y[r0 + k]);
                    const float yk = 0.5f * (Y[r1 + kp1] - Y[r1 + km1]);
                    const size_t idx = r1 + k;
                    jttRaw[idx] = yt * yt;
                    jkkRaw[idx] = yk * yk;
                    jtkRaw[idx] = yt * yk;
                }
            }
            smooth2D_3x3(jttRaw, jtt, scratch, T, K);
            smooth2D_3x3(jkkRaw, jkk, scratch, T, K);
            smooth2D_3x3(jtkRaw, jtk, scratch, T, K);

            if (shouldAbort(callingThread)) return;

            // ==================================================================
            // 軸2: 非因果マルチバンド音量微分 ΔL & ERB 16バンド広帯域同期性 W_sync
            //      累積和 (Prefix Sum) により任意窓長を O(1) で計算
            // ==================================================================
            std::vector<double> prefixPow(static_cast<size_t>(T + 1) * static_cast<size_t>(K), 0.0);
            for (int t = 0; t < T; ++t)
            {
                const size_t prevRow = static_cast<size_t>(t) * K;
                const size_t curRow  = static_cast<size_t>(t + 1) * K;
                for (int k = 0; k < K; ++k)
                {
                    const float mVal = mag[prevRow + k];
                    prefixPow[curRow + k] = prefixPow[prevRow + k] + static_cast<double>(mVal) * static_cast<double>(mVal);
                }
            }

            std::fill(wSync.begin(), wSync.end(), 0.0f);
            for (int t = 0; t < T; ++t)
            {
                const int a0 = t;
                const int a1 = std::min(T - 1, t + deltaFast);
                const int b0 = std::max(0, t - deltaSlow);
                const int b1 = std::max(0, t - 1);
                const double invA = 1.0 / static_cast<double>(a1 - a0 + 1);
                const double invB = 1.0 / static_cast<double>(b1 - b0 + 1);

                const size_t pA0 = static_cast<size_t>(a0) * K;
                const size_t pA1 = static_cast<size_t>(a1 + 1) * K;
                const size_t pB0 = static_cast<size_t>(b0) * K;
                const size_t pB1 = static_cast<size_t>(b1 + 1) * K;

                std::array<float, kNumErbBands> bandDeltaSum{};
                std::array<int, kNumErbBands>   bandCount{};

                for (int k = 0; k < K; ++k)
                {
                    const double eAfter  = std::max(0.0, (prefixPow[pA1 + k] - prefixPow[pA0 + k]) * invA);
                    const double eBefore = std::max(0.0, (prefixPow[pB1 + k] - prefixPow[pB0 + k]) * invB);

                    const float dl = std::max(0.0f, static_cast<float>(std::log((eAfter + 1.0e-7) / (eBefore + 1.0e-7))));
                    deltaL[static_cast<size_t>(t) * K + k] = dl;

                    const int b = binToErb[static_cast<size_t>(k)];
                    bandDeltaSum[static_cast<size_t>(b)] += dl;
                    bandCount[static_cast<size_t>(b)] += 1;
                }

                // 全 ERB バンド中、同時に立ち上がったバンドの割合
                int activeBands = 0;
                int validBands = 0;
                float totalBandOnset = 0.0f;
                for (int b = 0; b < kNumErbBands; ++b)
                {
                    if (bandCount[static_cast<size_t>(b)] <= 0) continue;
                    ++validBands;
                    const float meanDl = bandDeltaSum[static_cast<size_t>(b)] / static_cast<float>(bandCount[static_cast<size_t>(b)]);
                    totalBandOnset += std::tanh(0.6f * meanDl);
                    if (meanDl > 0.45f) ++activeBands;
                }

                const float syncVal = (validBands > 0)
                    ? (static_cast<float>(activeBands) / static_cast<float>(validBands))
                    : 0.0f;
                wSync[static_cast<size_t>(t)] = syncVal;

                if (outBroadbandOnsetFrames != nullptr && validBands > 0)
                {
                    const float frameOnset = (totalBandOnset / static_cast<float>(validBands)) * (0.35f + 0.65f * syncVal);
                    (*outBroadbandOnsetFrames)[static_cast<size_t>(t)] =
                        std::max((*outBroadbandOnsetFrames)[static_cast<size_t>(t)], frameOnset);
                }
            }

            if (shouldAbort(callingThread)) return;

            // ==================================================================
            // 軸3 (位相加速度 & 群遅延集中度) + 軸4 (尖度 & 倍音コーム) + 4軸統合
            // ==================================================================
            std::vector<float> groupDelay(static_cast<size_t>(K), 0.0f);

            for (int t = 0; t < T; ++t)
            {
                if ((t & 0x3F) == 0 && shouldAbort(callingThread)) return;

                const size_t row = static_cast<size_t>(t) * K;
                const int tm1 = std::max(0, t - 1);
                const int tp1 = std::min(T - 1, t + 1);
                const int tp2 = std::min(T - 1, t + 2);
                const size_t rowM1 = static_cast<size_t>(tm1) * K;
                const size_t rowP1 = static_cast<size_t>(tp1) * K;
                const size_t rowP2 = static_cast<size_t>(tp2) * K;

                const float snrFloor = fMax[static_cast<size_t>(t)] * 0.002f + 1.0e-6f; // ~ -54dB
                const float syncT = wSync[static_cast<size_t>(t)];

                // 局所群遅延 τ_g(t,k) = -princarg(φ(t,k+1) - φ(t,k)) (ゼロ位相窓なので直接取得)
                for (int k = 0; k < K - 1; ++k)
                    groupDelay[static_cast<size_t>(k)] = -wrapPhase(phi[row + k + 1] - phi[row + k]);
                groupDelay[static_cast<size_t>(K - 1)] = groupDelay[static_cast<size_t>(std::max(0, K - 2))];

                for (int k = 0; k < K; ++k)
                {
                    const size_t idx = row + k;
                    const float freq = binFreqHz[static_cast<size_t>(k)];
                    const float mVal = mag[idx];

                    // --- SNR 信頼度ゲート (極小エネルギーでの位相発散を抑制) ---
                    const float wSnr = smoothstep(snrFloor * 0.4f, snrFloor * 4.0f, mVal);

                    // --- 軸1: 2D 構造テンソル 固有値 & 異方性 & 傾斜 ---
                    const float a = jtt[idx];
                    const float b = jkk[idx];
                    const float c = jtk[idx];
                    const float trace = a + b;
                    const float diff  = a - b;
                    const float disc  = std::sqrt(diff * diff + 4.0f * c * c);
                    const float lam1  = 0.5f * (trace + disc);
                    const float lam2  = std::max(0.0f, 0.5f * (trace - disc));

                    const float cohRatio = (lam1 - lam2) / (lam1 + lam2 + 1.0e-7f);
                    const float aniso = cohRatio * cohRatio; // C(t,k) ∈ [0, 1]
                    const float noiseRegion = 1.0f - aniso;  // A_noise(t,k)

                    // cos(2θ) = (J_tt - J_kk) / disc: +1 = 垂直(Transient), -1 = 水平(Tonal)
                    const float cos2Theta = (disc > 1.0e-9f) ? (diff / disc) : 0.0f;
                    float orientP = 0.5f * (1.0f + cos2Theta); // 0=水平(Tonal), 1=垂直(Transient)

                    // 低域 (<550Hz) の斜めピッチスイープ軌跡を Tonal へ救済
                    if (freq < 550.0f && aniso > 0.25f)
                    {
                        const float lowFactor = 1.0f - smoothstep(220.0f, 550.0f, freq);
                        // 斜め成分（垂直に完全には立っていない && 勾配相関 c が有意）
                        const float isTilted = (orientP < 0.88f) ? (1.0f - smoothstep(0.68f, 0.90f, orientP)) : 0.0f;
                        const float sweepProtect = lowFactor * isTilted * (0.25f + 0.75f * prof.pitchSweepScore);
                        orientP = clamp01(orientP - sweepProtect * 0.75f);
                    }

                    const float T1 = aniso * (1.0f - orientP);
                    const float P1 = aniso * orientP;

                    // --- 軸2: 非因果マルチバンド音量変化 & 広帯域同期 ---
                    const float dl = deltaL[idx];
                    const float F_dyn = std::tanh(0.65f * dl) * (0.25f + 0.75f * syncT);
                    const float P2 = F_dyn;
                    const float T2 = (1.0f - F_dyn) * (1.0f - 0.5f * syncT) * (0.25f + 0.75f * aniso);

                    // --- 軸3: 複素位相加速度 (2階 + 低域3階差分) & 群遅延集中度 ---
                    const float d2 = std::abs(wrapPhase(phi[rowP1 + k] - 2.0f * phi[row + k] + phi[rowM1 + k]));
                    float dEff = d2;
                    if (freq < 600.0f && t + 2 < T)
                    {
                        // 3階差分: 線形ピッチスイープ (チャープ) でも位相加速度が 0 に収束
                        const float d2Next = wrapPhase(phi[rowP2 + k] - 2.0f * phi[rowP1 + k] + phi[row + k]);
                        const float d2Curr = wrapPhase(phi[rowP1 + k] - 2.0f * phi[row + k] + phi[rowM1 + k]);
                        const float d3 = std::abs(wrapPhase(d2Next - d2Curr));
                        const float swpBlend = 0.35f + 0.65f * prof.pitchSweepScore;
                        dEff = std::min(d2, d3 * (1.25f - 0.35f * swpBlend));
                    }
                    const float T3 = wSnr * std::exp(-1.9f * dEff);

                    // 隣接 5 ビンでの群遅延集中度 (分散が小さいほど全帯域同時発火インパルス)
                    const int gk0 = std::max(0, k - 2);
                    const int gk1 = std::min(K - 1, k + 2);
                    float gdMean = 0.0f;
                    for (int g = gk0; g <= gk1; ++g) gdMean += groupDelay[static_cast<size_t>(g)];
                    gdMean /= static_cast<float>(gk1 - gk0 + 1);

                    float gdVar = 0.0f;
                    for (int g = gk0; g <= gk1; ++g)
                    {
                        const float dd = wrapPhase(groupDelay[static_cast<size_t>(g)] - gdMean);
                        gdVar += dd * dd;
                    }
                    const float gdStd = std::sqrt(gdVar / static_cast<float>(gk1 - gk0 + 1));
                    // 広帯域同期または強い立ち上がりと掛け合わせて単一正弦波と峻別
                    const float P3 = wSnr * std::exp(-2.2f * gdStd) * (0.20f + 0.80f * std::max(syncT, F_dyn));

                    // --- 軸4: 局所スペクトル尖度 (Tonality) & 倍音コーム一致度 ---
                    const int bk0 = std::max(0, k - 5);
                    const int bk1 = std::min(K - 1, k + 5);
                    float bgSum = 0.0f;
                    int bgN = 0;
                    for (int bk = bk0; bk <= bk1; ++bk)
                    {
                        if (std::abs(bk - k) <= 1) continue;
                        bgSum += Y[row + bk];
                        ++bgN;
                    }
                    const float bgMean = (bgN > 0) ? (bgSum / static_cast<float>(bgN)) : Y[idx];
                    const float prominence = std::max(0.0f, Y[idx] - bgMean);
                    const float peakSharp = std::tanh(1.6f * prominence);

                    // 倍音コーム (2k, 3k または k/2 にも突出があるか)
                    float combScore = 0.0f;
                    if (k >= 2 && k * 2 < K)
                    {
                        const float y2k = Y[row + k * 2];
                        const float y2bg = 0.5f * (Y[row + std::max(0, k * 2 - 2)] + Y[row + std::min(K - 1, k * 2 + 2)]);
                        if (y2k > y2bg + 0.12f) combScore += 0.5f;
                    }
                    if (k >= 2 && k * 3 < K)
                    {
                        const float y3k = Y[row + k * 3];
                        const float y3bg = 0.5f * (Y[row + std::max(0, k * 3 - 2)] + Y[row + std::min(K - 1, k * 3 + 2)]);
                        if (y3k > y3bg + 0.12f) combScore += 0.35f;
                    }
                    if (k >= 4)
                    {
                        const int kh = k >> 1;
                        const float yhk = Y[row + kh];
                        const float yhbg = 0.5f * (Y[row + std::max(0, kh - 2)] + Y[row + std::min(K - 1, kh + 2)]);
                        if (yhk > yhbg + 0.12f) combScore += 0.35f;
                    }
                    combScore = clamp01(combScore);

                    const float T4 = clamp01(0.70f * peakSharp + 0.30f * combScore);
                    const float P4 = (1.0f - peakSharp) * (0.30f + 0.70f * F_dyn);

                    // ==========================================================
                    // Stage 3: 周波数帯域信頼度重み付け + 非周期ノイズ動的帰属
                    // ==========================================================
                    const float hiWeight = smoothstep(300.0f, 2500.0f, freq); // 0=低域, 1=高域
                    const float loWeight = 1.0f - hiWeight;

                    // 方向性のある成分 (Tonal / Transient) の4軸統合スコア
                    float sT = (0.30f + 0.08f * loWeight) * T1
                             + (0.16f)                    * T2
                             + (0.28f + 0.12f * loWeight) * T3
                             + (0.26f + 0.05f * prof.polyphonicScore) * T4;

                    float sP = (0.28f + 0.06f * hiWeight) * P1
                             + (0.34f + 0.10f * hiWeight) * P2
                             + (0.24f + 0.08f * hiWeight) * P3
                             + (0.14f)                    * P4;

                    // 非周期ノイズ領域 (A_noise = 1 - C) の時間包絡連動動的帰属 + NOISE ノブ
                    const float etaAuto = clamp01(0.15f + 0.85f * F_dyn);
                    const float etaNoise = clamp01(etaAuto + noiseOffset);
                    const float noiseWeight = 0.55f * noiseRegion;
                    sP += noiseWeight * etaNoise;
                    sT += noiseWeight * (1.0f - etaNoise);

                    // パス役割別のしきい値調整 & ユーザー SPLIT ノブ
                    float roleBiasP = splitMul * 1.35f; // 中央(0%)でアタックが力強く抜ける基準バランス
                    switch (role)
                    {
                        case PassRole::Pass1_LongTonal:
                            // Pass 1 は高信頼度の持続倍音のみを先行剥離（アタックやノイズの吸い込み防止）
                            roleBiasP *= (1.45f - 0.30f * prof.polyphonicScore);
                            break;
                        case PassRole::Pass2_MidBody:
                            // Pass 2 はピッチスイープや胴鳴りを Tonal 側へ保護しつつ中域持続を抽出
                            roleBiasP *= (1.20f - 0.30f * prof.pitchSweepScore);
                            break;
                        case PassRole::Pass3_ShortAttack:
                            // Pass 3 は残差から鋭いアタック・指定ノイズを明確に抽出
                            roleBiasP *= 1.25f;
                            break;
                        case PassRole::Pass4_SpikeRescue:
                            // Pass 4a: Tonal から明確に漏れ出た広帯域スパイクだけ救出
                            roleBiasP *= 0.85f;
                            break;
                        case PassRole::Pass4_RingCleanup:
                            // Pass 4b: Transient から漏れ出た狭帯域リンギングだけ厳格返却
                            roleBiasP *= 1.65f;
                            break;
                    }

                    sP = std::max(1.0e-5f, sP * roleBiasP);
                    sT = std::max(1.0e-5f, sT);

                    // Wiener 型ソフトマスク
                    const float spPow = std::pow(sP, wienerExp);
                    const float stPow = std::pow(sT, wienerExp);
                    float mP = spPow / (spPow + stPow + kEps);

                    // カスケード乗算劣化の防止:
                    // Pass 1 / Pass 2 は「高信頼度 Tonal (高異方性/高尖度/高位相安定)」だけを剥離し、
                    // 曖昧なアタック・ノイズは残差 r1 -> r2 へ無傷で通して Pass 3 短窓に委ねる！
                    if (role == PassRole::Pass1_LongTonal)
                    {
                        const float harmonicCert = clamp01(0.45f * aniso + 0.30f * T3 + 0.25f * T4);
                        const float rawT = (1.0f - mP) * smoothstep(0.28f, 0.65f, harmonicCert);
                        const float gatedT = smoothstep(0.45f, 0.82f, rawT);
                        mP = 1.0f - gatedT;
                    }
                    else if (role == PassRole::Pass2_MidBody)
                    {
                        // 低域ピッチスイープは確度要件を緩めて Tonal へ確実に保護
                        const float swpBoost = (freq < 550.0f) ? (0.35f * prof.pitchSweepScore) : 0.0f;
                        const float harmonicCert = clamp01(0.40f * aniso + 0.35f * T3 + 0.25f * T4 + swpBoost);
                        const float rawT = (1.0f - mP) * smoothstep(0.25f, 0.60f, harmonicCert);
                        const float gatedT = smoothstep(0.42f, 0.78f, rawT);
                        mP = 1.0f - gatedT;
                    }
                    else if (role == PassRole::Pass4_SpikeRescue)
                    {
                        mP = smoothstep(0.55f, 0.85f, mP) * 0.90f;
                    }
                    else if (role == PassRole::Pass4_RingCleanup)
                    {
                        // 明確に線状・狭帯域のリンギング成分のみ返却（広帯域アタックやノイズは維持）
                        const float ringCert = clamp01(0.50f * T3 + 0.50f * T4);
                        const float mT = (1.0f - mP) * smoothstep(0.40f, 0.75f, ringCert);
                        const float leakT = smoothstep(0.60f, 0.88f, mT) * 0.80f;
                        mP = 1.0f - leakT;
                    }

                    localMask[idx] = mP;
                }
            }

            // マスクの微小 2D 平滑化 (ミュージカルノイズ防止、FOCUS が低いほど滑らか)
            const float smoothBlend = 0.65f - 0.45f * params.focusSharpness; // 0.65 .. 0.20
            smooth2D_3x3(localMask, outMaskP[ch], scratch, T, K);
            for (size_t i = 0; i < total; ++i)
                outMaskP[ch][i] = clamp01((1.0f - smoothBlend) * localMask[i] + smoothBlend * outMaskP[ch][i]);
        }

        // ======================================================================
        // Stage 3-2: ステレオ相関適応マスク (チャンネル間コヒーレンス γ_LR)
        // ======================================================================
        if (C == 2 && !shouldAbort(callingThread))
        {
            // 局所 3x3 近傍のクロススペクトル平均からコヒーレンス γ_LR(t,k) を算出
            std::vector<float> crossReRaw(total), crossImRaw(total), powLRaw(total), powRRaw(total);
            std::vector<float> crossRe(total), crossIm(total), powL(total), powR(total);

            for (size_t i = 0; i < total; ++i)
            {
                const float rL = stft.re[0][i], iL = stft.im[0][i];
                const float rR = stft.re[1][i], iR = stft.im[1][i];
                // X_L * conj(X_R) = (rL*rR + iL*iR) + j(iL*rR - rL*iR)
                crossReRaw[i] = rL * rR + iL * iR;
                crossImRaw[i] = iL * rR - rL * iR;
                powLRaw[i]    = rL * rL + iL * iL;
                powRRaw[i]    = rR * rR + iR * iR;
            }

            smooth2D_3x3(crossReRaw, crossRe, scratch, T, K);
            smooth2D_3x3(crossImRaw, crossIm, scratch, T, K);
            smooth2D_3x3(powLRaw,    powL,    scratch, T, K);
            smooth2D_3x3(powRRaw,    powR,    scratch, T, K);

            for (size_t i = 0; i < total; ++i)
            {
                const float crossMag = std::sqrt(crossRe[i] * crossRe[i] + crossIm[i] * crossIm[i]);
                const float denom    = std::sqrt(std::max(0.0f, powL[i] * powR[i])) + kEps;
                const float gammaLR  = clamp01(crossMag / denom);

                const float eL = stft.mag[0][i] * stft.mag[0][i];
                const float eR = stft.mag[1][i] * stft.mag[1][i];
                const float mL = outMaskP[0][i];
                const float mR = outMaskP[1][i];
                const float mCommon = (eL * mL + eR * mR) / (eL + eR + kEps);

                outMaskP[0][i] = clamp01(gammaLR * mCommon + (1.0f - gammaLR) * mL);
                outMaskP[1][i] = clamp01(gammaLR * mCommon + (1.0f - gammaLR) * mR);
            }
        }
    }

    // ヘルパー: バッファの差分 (out = a - b)
    void subtractBuffers(const juce::AudioBuffer<float>& a,
                         const juce::AudioBuffer<float>& b,
                         juce::AudioBuffer<float>& out)
    {
        const int C = a.getNumChannels();
        const int L = a.getNumSamples();
        out.setSize(C, L, false, false, true);
        for (int ch = 0; ch < C; ++ch)
        {
            const float* pa = a.getReadPointer(ch);
            const float* pb = b.getReadPointer(std::min(ch, b.getNumChannels() - 1));
            float* po = out.getWritePointer(ch);
            for (int i = 0; i < L; ++i)
                po[i] = pa[i] - pb[i];
        }
    }

    void addIntoBuffer(juce::AudioBuffer<float>& dst, const juce::AudioBuffer<float>& src, float scale = 1.0f)
    {
        const int C = std::min(dst.getNumChannels(), src.getNumChannels());
        const int L = std::min(dst.getNumSamples(), src.getNumSamples());
        for (int ch = 0; ch < C; ++ch)
        {
            float* pd = dst.getWritePointer(ch);
            const float* ps = src.getReadPointer(ch);
            for (int i = 0; i < L; ++i)
                pd[i] += ps[i] * scale;
        }
    }

    // --------------------------------------------------------------------------
    // Stage 5: TKEO + 広帯域オンセット融合プリリンギング消去ゲート
    // --------------------------------------------------------------------------
    void applyTkeoPreRingingGate(juce::AudioBuffer<float>& xP,
                                 const std::vector<float>& broadbandOnsetFrames,
                                 int shortFftSize,
                                 int shortHopSize,
                                 double sampleRate,
                                 const SeparationParams& params,
                                 const SeparationProfile& prof,
                                 juce::Thread* callingThread)
    {
        const int L = xP.getNumSamples();
        const int C = xP.getNumChannels();
        if (L <= 4 || C <= 0) return;

        // 1. サンプル単位 TKEO Ψ[n] = max(0, x[n]^2 - x[n-1]*x[n+1]) + 高速RMS (低域キック救済)
        std::vector<float> tkeo(static_cast<size_t>(L), 0.0f);
        std::vector<float> fastEnv(static_cast<size_t>(L), 0.0f);

        const float* p0 = xP.getReadPointer(0);
        const float* p1 = (C > 1) ? xP.getReadPointer(1) : p0;

        float maxTkeo = 0.0f;
        float maxEnv = 0.0f;
        const float envAlpha = std::exp(-1.0f / static_cast<float>(std::max(1.0, 0.0012 * sampleRate)));
        float envState = 0.0f;

        for (int i = 0; i < L; ++i)
        {
            const int im1 = std::max(0, i - 1);
            const int ip1 = std::min(L - 1, i + 1);

            const float psi0 = std::max(0.0f, p0[i] * p0[i] - p0[im1] * p0[ip1]);
            const float psi1 = (C > 1) ? std::max(0.0f, p1[i] * p1[i] - p1[im1] * p1[ip1]) : psi0;
            const float psi = std::sqrt(0.5f * (psi0 + psi1)); // 振幅スケールへ圧縮
            tkeo[static_cast<size_t>(i)] = psi;
            if (psi > maxTkeo) maxTkeo = psi;

            const float a = std::max(std::abs(p0[i]), std::abs(p1[i]));
            envState = std::max(a, envState * envAlpha);
            fastEnv[static_cast<size_t>(i)] = envState;
            if (envState > maxEnv) maxEnv = envState;
        }

        if (maxEnv < 1.0e-5f) return;

        // 2. Pass 3 の短窓広帯域オンセット関数をサンプル領域へ線形補間して統合
        const int numOnsetFrames = static_cast<int>(broadbandOnsetFrames.size());
        std::vector<float> activity(static_cast<size_t>(L), 0.0f);
        const float invMaxTkeo = (maxTkeo > 1.0e-7f) ? (1.0f / maxTkeo) : 0.0f;
        const float invMaxEnv  = 1.0f / maxEnv;

        for (int i = 0; i < L; ++i)
        {
            if ((i & 0x3FFF) == 0 && shouldAbort(callingThread)) return;

            float wideVal = 0.0f;
            if (numOnsetFrames > 0)
            {
                // フレーム t の中心は start + N/2 = t*H - (N - H) + N/2 = t*H - N/2 + H
                const float fPos = (static_cast<float>(i) + static_cast<float>(shortFftSize >> 1) - static_cast<float>(shortHopSize))
                                 / static_cast<float>(shortHopSize);
                const int f0 = juce::jlimit(0, numOnsetFrames - 1, static_cast<int>(std::floor(fPos)));
                const int f1 = std::min(numOnsetFrames - 1, f0 + 1);
                const float frac = clamp01(fPos - static_cast<float>(f0));
                wideVal = broadbandOnsetFrames[static_cast<size_t>(f0)] * (1.0f - frac)
                        + broadbandOnsetFrames[static_cast<size_t>(f1)] * frac;
            }

            const float nTkeo = tkeo[static_cast<size_t>(i)] * invMaxTkeo;
            const float nEnv  = fastEnv[static_cast<size_t>(i)] * invMaxEnv;
            // 高域鋭敏 TKEO + 低域対応 Env + 短窓広帯域同期を融合
            activity[static_cast<size_t>(i)] = std::max({ nTkeo, nEnv * (0.45f + 0.55f * wideVal), nEnv * 0.55f });
        }

        // 3. オンセット開始点の精密ピン留め & 非因果ゲート生成
        //    tightness (0..1) と One-Shot 度 P_one に応じて自動適応
        const float tight = clamp01(params.tightness);
        const float oneShot = prof.oneShotScore;

        // プリリンギング検出しきい値 & ゲートフロア
        // tight=0.0 -> 0.92 (ノイズ余韻保持・自然), tight=0.5 -> 0.10 (デフォルト・高プリリンギング抑制), tight=1.0 -> 0.0 (完全ゲート)
        const float openThreshold = 0.045f + 0.095f * tight;
        const float gateFloor     = std::pow(1.0f - tight, 3.2f) * 0.92f;
        const int attackRampSmp   = std::max(4, static_cast<int>((0.0005 + (1.0 - tight) * 0.0012) * sampleRate)); // 0.5..1.7 ms
        const int holdSmp         = std::max(8, static_cast<int>((0.004 + (1.0 - tight) * 0.014 + (1.0 - oneShot) * 0.004) * sampleRate));
        const int releaseSmp      = std::max(16, static_cast<int>((0.010 + (1.0 - tight) * 0.032) * sampleRate));
        const int maxBacktrackSmp = std::max(16, static_cast<int>(0.005 * sampleRate)); // ピークから最大5ms逆探索

        // まず粗いアクティブマスクを作成 (プリリンギング領域はピークの6%未満なので閉じられる)
        std::vector<float> gate(static_cast<size_t>(L), 0.0f);

        // ピークから直前の立ち上がり開始点 n_on を逆探索してオンセット区間をマーク
        int i = 0;
        while (i < L)
        {
            if (activity[static_cast<size_t>(i)] >= openThreshold)
            {
                // ローカルウィンドウ内でピークを探す
                const int peakSearchEnd = std::min(L, i + static_cast<int>(0.008 * sampleRate));
                int peakIdx = i;
                float localPeak = activity[static_cast<size_t>(i)];
                for (int j = i + 1; j < peakSearchEnd; ++j)
                {
                    if (activity[static_cast<size_t>(j)] > localPeak)
                    {
                        localPeak = activity[static_cast<size_t>(j)];
                        peakIdx = j;
                    }
                }

                // ピークの 8% 到達点まで逆探索して精密な立ち上がり点 n_on を特定
                const float onsetCutoff = std::max(openThreshold * 0.45f, localPeak * (0.06f + 0.08f * tight));
                int nOn = peakIdx;
                const int backLimit = std::max(0, peakIdx - maxBacktrackSmp);
                while (nOn > backLimit && activity[static_cast<size_t>(nOn - 1)] >= onsetCutoff)
                    --nOn;

                // 先頭 2ms 以内のワンショットアタックは n=0 からフル開放して頭欠けを絶対防止
                if (nOn < static_cast<int>(0.002 * sampleRate))
                    nOn = 0;

                // アクティブ区間終端を探索
                int nEnd = peakIdx;
                const float sustainFloor = std::max(openThreshold * 0.55f, localPeak * (0.04f + 0.08f * tight));
                while (nEnd + 1 < L && activity[static_cast<size_t>(nEnd + 1)] >= sustainFloor)
                    ++nEnd;

                // 半余弦フェードイン (nOn - attackRampSmp .. nOn)
                if (nOn > 0)
                {
                    const int r0 = std::max(0, nOn - attackRampSmp);
                    const int rLen = std::max(1, nOn - r0);
                    for (int k = r0; k < nOn; ++k)
                    {
                        const float u = static_cast<float>(k - r0) / static_cast<float>(rLen);
                        const float rc = 0.5f * (1.0f - std::cos(kPi * u));
                        gate[static_cast<size_t>(k)] = std::max(gate[static_cast<size_t>(k)], rc);
                    }
                }

                // ホールド区間 (nOn .. nEnd + holdSmp)
                const int hEnd = std::min(L, nEnd + holdSmp);
                for (int k = nOn; k < hEnd; ++k)
                    gate[static_cast<size_t>(k)] = 1.0f;

                // 半余弦フェードアウト (hEnd .. hEnd + releaseSmp)
                const int relEnd = std::min(L, hEnd + releaseSmp);
                const int relLen = std::max(1, relEnd - hEnd);
                for (int k = hEnd; k < relEnd; ++k)
                {
                    const float u = static_cast<float>(k - hEnd) / static_cast<float>(relLen);
                    const float rc = 0.5f * (1.0f + std::cos(kPi * u));
                    gate[static_cast<size_t>(k)] = std::max(gate[static_cast<size_t>(k)], rc);
                }

                i = std::max(nEnd + 1, peakIdx + 1);
            }
            else
            {
                ++i;
            }
        }

        // 4. ゲート適用 (g_final = gateFloor + (1 - gateFloor) * gate)
        for (int ch = 0; ch < C; ++ch)
        {
            float* dst = xP.getWritePointer(ch);
            for (int s = 0; s < L; ++s)
            {
                const float gFinal = gateFloor + (1.0f - gateFloor) * gate[static_cast<size_t>(s)];
                dst[s] *= gFinal;
            }
        }
    }
} // anonymous namespace

// ==============================================================================
// Hybrid4DSeparator::separate — Stage 0 〜 Stage 5 統合パイプライン
// ==============================================================================
void Hybrid4DSeparator::separate(const juce::AudioBuffer<float>& input,
                                 double sampleRate,
                                 const SeparationParams& params,
                                 juce::AudioBuffer<float>& outTrans,
                                 juce::AudioBuffer<float>& outTonal,
                                 SeparationProfile& outProfile,
                                 std::atomic<float>& progressAtom,
                                 juce::Thread* callingThread)
{
    progressAtom.store(0.0f, std::memory_order_relaxed);
    const int L = input.getNumSamples();
    const int C = std::min(2, input.getNumChannels());

    outTrans.setSize(C, L, false, false, true);
    outTonal.setSize(C, L, false, false, true);
    outTrans.clear();
    outTonal.clear();
    outProfile = SeparationProfile{};

    if (L <= 0 || C <= 0)
    {
        progressAtom.store(1.0f, std::memory_order_relaxed);
        return;
    }

    const double sr = (sampleRate > 0.0) ? sampleRate : 44100.0;
    const double durSec = static_cast<double>(L) / sr;

    // 入力のクリーンコピー（2ch上限正規化）
    juce::AudioBuffer<float> xOrig(C, L);
    for (int ch = 0; ch < C; ++ch)
        xOrig.copyFrom(ch, 0, input, ch, 0, L);

    // 高サンプルレート (96kHz等) 自動スケーリング
    const int srShift = (sr > 64000.0) ? 1 : 0;
    const int orderLong  = 12 + srShift; // 4096 @ 48kHz (~85ms)
    const int orderMid   = 10 + srShift; // 1024 @ 48kHz (~21ms)
    const int orderShort = 8  + srShift; // 256  @ 48kHz (~5.3ms)

    // オーバーラップ: 基本 87.5% (8x)。長尺素材 (15秒超) の短窓のみ 75% (4x) でメモリ保護
    const int ovLong  = 8;
    const int ovMid   = 8;
    const int ovShort = (durSec > 15.0) ? 4 : 8;

    // ==========================================================================
    // Stage 0: 全体事前スキャン (連続プロファイリング)
    // ==========================================================================
    outProfile = analyzeGlobalProfile(xOrig, sr, callingThread);
    if (shouldAbort(callingThread)) return;
    progressAtom.store(0.06f, std::memory_order_relaxed);

    // ==========================================================================
    // Stage 4 - Pass 1: 長窓 (N_L=4096) で高信頼度の定常持続倍音 x_{T,1} を先行抽出
    // ==========================================================================
    juce::AudioBuffer<float> xT1, r1;
    {
        StftData stftL;
        computeZeroPhaseStft(xOrig, orderLong, ovLong, stftL, callingThread);
        if (shouldAbort(callingThread)) return;

        std::vector<float> maskP[2], maskT[2];
        compute4DAxisMasks(stftL, sr, params, outProfile, PassRole::Pass1_LongTonal, maskP, nullptr, callingThread);
        if (shouldAbort(callingThread)) return;

        for (int ch = 0; ch < C; ++ch)
        {
            maskT[ch].resize(maskP[ch].size());
            for (size_t i = 0; i < maskP[ch].size(); ++i)
                maskT[ch][i] = 1.0f - maskP[ch][i];
        }

        synthesizeZeroPhaseIstft(stftL, maskT, xT1, callingThread);
        if (shouldAbort(callingThread)) return;
    } // stftL を即座に解放してピークメモリを抑制

    subtractBuffers(xOrig, xT1, r1);
    progressAtom.store(0.28f, std::memory_order_relaxed);

    // ==========================================================================
    // Stage 4 - Pass 2: 中窓 (N_M=1024) でピッチスイープ・胴鳴り x_{T,2} を抽出
    // ==========================================================================
    juce::AudioBuffer<float> xT2, r2;
    {
        StftData stftM;
        computeZeroPhaseStft(r1, orderMid, ovMid, stftM, callingThread);
        if (shouldAbort(callingThread)) return;

        std::vector<float> maskP[2], maskT[2];
        compute4DAxisMasks(stftM, sr, params, outProfile, PassRole::Pass2_MidBody, maskP, nullptr, callingThread);
        if (shouldAbort(callingThread)) return;

        for (int ch = 0; ch < C; ++ch)
        {
            maskT[ch].resize(maskP[ch].size());
            for (size_t i = 0; i < maskP[ch].size(); ++i)
                maskT[ch][i] = 1.0f - maskP[ch][i];
        }

        synthesizeZeroPhaseIstft(stftM, maskT, xT2, callingThread);
        if (shouldAbort(callingThread)) return;
    }

    subtractBuffers(r1, xT2, r2);
    progressAtom.store(0.52f, std::memory_order_relaxed);

    // ==========================================================================
    // Stage 4 - Pass 3: 短窓 (N_S=256) で衝撃成分 x_{P,raw} と残留持続 x_{T,3} を分離
    // ==========================================================================
    juce::AudioBuffer<float> xP, xT3;
    std::vector<float> broadbandOnsetFrames;
    const int shortFftSize = 1 << orderShort;
    const int shortHopSize = std::max(1, shortFftSize / ovShort);
    {
        StftData stftS;
        computeZeroPhaseStft(r2, orderShort, ovShort, stftS, callingThread);
        if (shouldAbort(callingThread)) return;

        std::vector<float> maskP[2];
        compute4DAxisMasks(stftS, sr, params, outProfile, PassRole::Pass3_ShortAttack, maskP, &broadbandOnsetFrames, callingThread);
        if (shouldAbort(callingThread)) return;

        synthesizeZeroPhaseIstft(stftS, maskP, xP, callingThread);
        if (shouldAbort(callingThread)) return;
    }

    subtractBuffers(r2, xP, xT3);
    progressAtom.store(0.74f, std::memory_order_relaxed);

    // ==========================================================================
    // Stage 4 - Pass 4: 1回相互フィードバック再精錬
    //   4a: 暫定 Tonal 合計から漏れ出た鋭い広帯域スパイクを xP へ移送
    //   4b: 暫定 Transient から漏れ出た狭帯域リンギングを xT へ返却
    // ==========================================================================
    {
        // 4a: x_{T,sum} = x_{T,1} + x_{T,2} + x_{T,3} を短窓で検査
        juce::AudioBuffer<float> xTsum(C, L);
        xTsum.makeCopyOf(xT1);
        addIntoBuffer(xTsum, xT2, 1.0f);
        addIntoBuffer(xTsum, xT3, 1.0f);

        juce::AudioBuffer<float> leakedSpikes;
        {
            StftData stftS2;
            computeZeroPhaseStft(xTsum, orderShort, ovShort, stftS2, callingThread);
            if (shouldAbort(callingThread)) return;

            std::vector<float> maskRescue[2];
            compute4DAxisMasks(stftS2, sr, params, outProfile, PassRole::Pass4_SpikeRescue, maskRescue, nullptr, callingThread);
            if (shouldAbort(callingThread)) return;

            synthesizeZeroPhaseIstft(stftS2, maskRescue, leakedSpikes, callingThread);
            if (shouldAbort(callingThread)) return;
        }
        addIntoBuffer(xP, leakedSpikes, 1.0f);
        progressAtom.store(0.84f, std::memory_order_relaxed);

        // 4b: xP を長窓で検査して狭帯域リンギングを除去
        juce::AudioBuffer<float> xPClean;
        {
            StftData stftL2;
            computeZeroPhaseStft(xP, orderLong, ovLong, stftL2, callingThread);
            if (shouldAbort(callingThread)) return;

            std::vector<float> maskKeepP[2];
            compute4DAxisMasks(stftL2, sr, params, outProfile, PassRole::Pass4_RingCleanup, maskKeepP, nullptr, callingThread);
            if (shouldAbort(callingThread)) return;

            synthesizeZeroPhaseIstft(stftL2, maskKeepP, xPClean, callingThread);
            if (shouldAbort(callingThread)) return;
        }
        xP = std::move(xPClean);
        progressAtom.store(0.92f, std::memory_order_relaxed);
    }

    // ==========================================================================
    // Stage 5: TKEO + 広帯域オンセット融合プリリンギング消去ゲート & 完全再構成
    //   x_transient[n] = g[n] * x_P[n]
    //   x_tonal[n]     = x[n] - x_transient[n]   (Null テスト完全通過保証)
    // ==========================================================================
    applyTkeoPreRingingGate(xP, broadbandOnsetFrames, shortFftSize, shortHopSize, sr, params, outProfile, callingThread);
    if (shouldAbort(callingThread)) return;

    outTrans = std::move(xP);
    subtractBuffers(xOrig, outTrans, outTonal);

    // 数値安全ガード (万一の NaN/Inf をゼロ化しつつ完全再構成を維持)
    for (int ch = 0; ch < C; ++ch)
    {
        float* pt = outTrans.getWritePointer(ch);
        float* po = outTonal.getWritePointer(ch);
        const float* px = xOrig.getReadPointer(ch);
        for (int s = 0; s < L; ++s)
        {
            if (!std::isfinite(pt[s])) pt[s] = 0.0f;
            po[s] = px[s] - pt[s];
        }
    }

    progressAtom.store(1.0f, std::memory_order_relaxed);
}
