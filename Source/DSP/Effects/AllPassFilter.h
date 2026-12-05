#pragma once

#include "AudioEffect.h"
#include "Vec2d.h"
#include <array>
#include <cmath>
#include <algorithm>
#include <atomic>

#if defined(_MSC_VER)
 #define ANATOMY_RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
 #define ANATOMY_RESTRICT __restrict__
#else
 #define ANATOMY_RESTRICT
#endif

/**
 * AllPassFilter (AP_Filter — Kilohearts Disperser 型 ×1 / ×2 / ×4 最大128段オールパスフィルター)
 *
 * - 倍精度 (double) Cytomic 線形台形積分型状態変数フィルター (TPT-SVF) の並列境界形
 * - ステレオ L/R 同時 SIMD (Vec2d) + 4段レジスタタイリング (全128段が 4KB で L1 キャッシュ完結)
 * - 32 サンプルサブブロック制御レート間引き線形係数補間 + 静的ファストパス
 * - オンデマンド状態クリア + 15ms レイズドコサイン・クロスフェードによる無クリック ×1/×2/×4 & 段数切替
 * - Pinch (Q: 0.5〜10.0) 乗算平滑化 + 0 dBFS 保護セーフティクリッパー
 * - ゼロレイテンシ (PDC 0 サンプル) + 閉形式による厳密な群遅延・テイル長算出
 */
class AllPassFilter final : public AudioEffect
{
public:
    static constexpr int MaxBaseStages = 32;
    static constexpr int MaxStages     = 128; // ×4 モード上限 (32 * 4)
    static constexpr int SubBlockSize  = 32;  // 制御レート間引き幅 K=32

    struct SVFCoeffs
    {
        double a1 = 1.0, a2 = 0.0, a3 = 0.0, k2 = 0.0;

        static inline SVFCoeffs makeAllPass(double fc, double q, double sr) noexcept
        {
            const double safeSr = (sr > 1000.0) ? sr : 44100.0;
            const double clampedFc = std::clamp(fc, 10.0, safeSr * 0.45);
            const double clampedQ  = std::clamp(q, 0.5, 10.0);
            const double g  = std::tan(juce::MathConstants<double>::pi * clampedFc / safeSr);
            const double k  = 1.0 / clampedQ;
            const double a1 = 1.0 / (1.0 + g * (g + k));
            const double a2 = g * a1;
            const double a3 = g * a2;
            return { a1, a2, a3, 2.0 * k };
        }
    };

    /**
     * 1段あたりの2次オールパスフィルター群遅延 τ_g(f) [秒] の厳密閉形式。
     */
    static inline double computeStageGroupDelaySec(double freqHz, double fc, double q) noexcept
    {
        const double clampedFc = std::clamp(fc, 10.0, 22000.0);
        const double clampedQ  = std::clamp(q, 0.5, 10.0);
        const double w0 = juce::MathConstants<double>::twoPi * clampedFc;
        const double w  = juce::MathConstants<double>::twoPi * std::max(0.0, freqHz);
        const double w0Sq = w0 * w0;
        const double wSq  = w * w;
        const double diff = w0Sq - wSq;
        const double damp = (w * w0) / clampedQ;
        const double denom = diff * diff + damp * damp;
        if (denom <= 1.0e-18)
            return 0.0;
        return ((2.0 * w0 / clampedQ) * (w0Sq + wSq)) / denom;
    }

    /**
     * N段カスケード時の最大群遅延 max(τ_g,N(fc), τ_g,N(0)) [秒]。
     * getTailLengthSeconds() や EXPORT テイル長、群遅延グラフのスケール計算に共通使用。
     */
    static inline double computeMaxGroupDelaySec(int totalStages, double fc, double q) noexcept
    {
        if (totalStages <= 0) return 0.0;
        const double clampedFc = std::clamp(fc, 10.0, 22000.0);
        const double clampedQ  = std::clamp(q, 0.5, 10.0);
        const double tauFc = (2.0 * clampedQ) / (juce::MathConstants<double>::pi * clampedFc);
        const double tauDc = 1.0 / (juce::MathConstants<double>::pi * clampedQ * clampedFc);
        return static_cast<double>(totalStages) * std::max(tauFc, tauDc);
    }

    static inline int modeIndexToMultiplier(int modeIdx) noexcept
    {
        if (modeIdx == 1) return 2;
        if (modeIdx == 2) return 4;
        return 1;
    }

    AllPassFilter() = default;
    ~AllPassFilter() override = default;

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        currentSampleRate = (sampleRate > 1000.0) ? sampleRate : 44100.0;

        freqSmoother.reset(currentSampleRate, 0.025); // 25ms 乗算平滑化
        qSmoother.reset(currentSampleRate, 0.035);    // 35ms 乗算平滑化 (Q=10→0.5 急変保護)
        gainSmoother.reset(currentSampleRate, 0.010); // 10ms リニア平滑化
        mixSmoother.reset(currentSampleRate, 0.010);

        snapParametersToTarget();
        reset();
    }

    void reset() noexcept override
    {
        bank.resetAll();
        activeStages = computeTargetStages();
        prevStages   = activeStages;
        xfadeRemaining = 0;
        xfadeTotal     = 0;
    }

    /**
     * オフライン波形レンダリング / EXPORT 用: 平滑化ランプとクロスフェードを即座にターゲット値へ収束させる。
     */
    void snapParametersToTarget() noexcept
    {
        const double fc = std::clamp(static_cast<double>(frequencyHz), 20.0, currentSampleRate * 0.45);
        const double q  = std::clamp(static_cast<double>(pinchQ), 0.5, 10.0);
        const double g  = std::pow(10.0, static_cast<double>(outputGainDb) / 20.0);
        const double m  = std::clamp(static_cast<double>(mixAmount), 0.0, 1.0);

        freqSmoother.setCurrentAndTargetValue(fc);
        qSmoother.setCurrentAndTargetValue(q);
        gainSmoother.setCurrentAndTargetValue(g);
        mixSmoother.setCurrentAndTargetValue(m);

        currentCoeffs = SVFCoeffs::makeAllPass(fc, q, currentSampleRate);
        cachedCoeffFc = fc;
        cachedCoeffQ  = q;
        cachedCoeffSr = currentSampleRate;
        activeStages  = computeTargetStages();
        prevStages    = activeStages;
        xfadeRemaining = 0;
        xfadeTotal     = 0;
    }

    // --- パラメータセッター (RT安全) ---
    void setFrequency(float hz) noexcept    { frequencyHz = std::clamp(hz, 20.0f, 20000.0f); }
    void setAmount(int baseStages) noexcept { amountBase = std::clamp(baseStages, 0, MaxBaseStages); }
    void setPinch(float q) noexcept         { pinchQ = std::clamp(q, 0.5f, 10.0f); }
    void setCascadeMode(int mode) noexcept  { cascadeMode = std::clamp(mode, 0, 2); }
    void setOutputGainDb(float db) noexcept { outputGainDb = std::clamp(db, -12.0f, 12.0f); }
    void setSafetyClip(bool on) noexcept    { safetyClipOn = on; }

    float getFrequency() const noexcept     { return frequencyHz; }
    int   getAmount() const noexcept        { return amountBase; }
    float getPinch() const noexcept         { return pinchQ; }
    int   getCascadeMode() const noexcept   { return cascadeMode; }
    float getOutputGainDb() const noexcept  { return outputGainDb; }
    bool  isSafetyClipOn() const noexcept   { return safetyClipOn; }
    int   getTotalActiveStages() const noexcept { return computeTargetStages(); }

    double getEstimatedTailSeconds() const noexcept
    {
        if (!active || mixAmount <= 0.0001f) return 0.0;
        const int n = computeTargetStages();
        if (n <= 0) return 0.0;
        return std::min(20.0, computeMaxGroupDelaySec(n, static_cast<double>(frequencyHz), static_cast<double>(pinchQ)) * 2.5);
    }

    void process(juce::AudioBuffer<float>& buffer) noexcept override
    {
        if (!active) return;

        // 128段倍精度 IIR の減衰テイルでの非正規化数 (denormal) ストールを全呼び出し経路で完全防止
        juce::ScopedNoDenormals noDenormals;

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        if (numSamples <= 0 || numChannels <= 0) return;

        const double targetFc   = std::clamp(static_cast<double>(frequencyHz), 20.0, currentSampleRate * 0.45);
        const double targetQ    = std::clamp(static_cast<double>(pinchQ), 0.5, 10.0);
        const double targetGain = std::pow(10.0, static_cast<double>(outputGainDb) / 20.0);
        const double targetMix  = std::clamp(static_cast<double>(mixAmount), 0.0, 1.0);
        const int targetStages  = computeTargetStages();

        freqSmoother.setTargetValue(targetFc);
        qSmoother.setTargetValue(targetQ);
        gainSmoother.setTargetValue(targetGain);
        mixSmoother.setTargetValue(targetMix);

        // 完全バイパス条件 (0段・クロスフェード無し・出力ゲインほぼ0dB・クリップOFF)
        if (targetStages == 0 && activeStages == 0 && xfadeRemaining == 0
            && !gainSmoother.isSmoothing() && std::abs(targetGain - 1.0) < 1.0e-5 && !safetyClipOn)
        {
            freqSmoother.skip(numSamples);
            qSmoother.skip(numSamples);
            mixSmoother.skip(numSamples);
            return;
        }

        float* chL = buffer.getWritePointer(0);
        float* chR = (numChannels > 1) ? buffer.getWritePointer(1) : nullptr;

        alignas(32) Vec2d dryBuf[SubBlockSize];
        alignas(32) Vec2d wetBuf[SubBlockSize];
        alignas(32) Vec2d tapBuf[SubBlockSize];

        int offset = 0;
        while (offset < numSamples)
        {
            const int len = std::min(SubBlockSize, numSamples - offset);

            // 1. 段数 / ×1・×2・×4 切替検知 (クロスフェード完了までラッチ待機)
            if (targetStages != activeStages && xfadeRemaining == 0)
            {
                prevStages = activeStages;
                activeStages = targetStages;
                if (activeStages > prevStages)
                    bank.resetRange(prevStages, activeStages); // 新規起動バンクをオンデマンド状態クリア

                xfadeTotal = std::max(16, static_cast<int>(std::round(0.015 * currentSampleRate))); // 15 ms
                xfadeRemaining = xfadeTotal;
            }

            // 2. 入力を Vec2d サブブロックへロード (モノラル/ステレオ統一)
            if (chR != nullptr)
            {
                for (int n = 0; n < len; ++n)
                {
                    const Vec2d x(static_cast<double>(chL[offset + n]), static_cast<double>(chR[offset + n]));
                    dryBuf[n] = x;
                    wetBuf[n] = x;
                }
            }
            else
            {
                for (int n = 0; n < len; ++n)
                {
                    const Vec2d x(static_cast<double>(chL[offset + n]), 0.0);
                    dryBuf[n] = x;
                    wetBuf[n] = x;
                }
            }

            // 3. 係数計算 (静的ファストパス vs 32サンプル線形係数補間)
            const bool isModulating = freqSmoother.isSmoothing() || qSmoother.isSmoothing();
            SVFCoeffs cStart = currentCoeffs;
            SVFCoeffs cDelta{};

            if (isModulating)
            {
                const double fcEnd = freqSmoother.skip(len);
                const double qEnd  = qSmoother.skip(len);
                const SVFCoeffs cEnd = SVFCoeffs::makeAllPass(fcEnd, qEnd, currentSampleRate);
                const double invLen = 1.0 / static_cast<double>(len);
                cDelta.a1 = (cEnd.a1 - cStart.a1) * invLen;
                cDelta.a2 = (cEnd.a2 - cStart.a2) * invLen;
                cDelta.a3 = (cEnd.a3 - cStart.a3) * invLen;
                cDelta.k2 = (cEnd.k2 - cStart.k2) * invLen;
                currentCoeffs = cEnd;
                cachedCoeffFc = fcEnd;
                cachedCoeffQ  = qEnd;
                cachedCoeffSr = currentSampleRate;
            }
            else
            {
                const double fcNow = freqSmoother.getCurrentValue();
                const double qNow  = qSmoother.getCurrentValue();
                if (fcNow != cachedCoeffFc || qNow != cachedCoeffQ || currentSampleRate != cachedCoeffSr)
                {
                    currentCoeffs = SVFCoeffs::makeAllPass(fcNow, qNow, currentSampleRate);
                    cachedCoeffFc = fcNow;
                    cachedCoeffQ  = qNow;
                    cachedCoeffSr = currentSampleRate;
                }
                cStart = currentCoeffs;
            }

            // 4. バンク処理 (通常 1 パス / 15ms 切替遷移時のみ 2 タップ・レイズドコサインブレンド)
            if (xfadeRemaining > 0)
            {
                const int lowStages  = std::min(prevStages, activeStages);
                const int highStages = std::max(prevStages, activeStages);

                if (lowStages > 0)
                {
                    if (isModulating) bank.processRangeRamped(wetBuf, len, 0, lowStages, cStart, cDelta);
                    else              bank.processRangeStatic(wetBuf, len, 0, lowStages, cStart);
                }

                // 低い側のタップ出力をスタック配列へ退避
                for (int n = 0; n < len; ++n)
                    tapBuf[n] = wetBuf[n];

                if (highStages > lowStages)
                {
                    if (isModulating) bank.processRangeRamped(wetBuf, len, lowStages, highStages, cStart, cDelta);
                    else              bank.processRangeStatic(wetBuf, len, lowStages, highStages, cStart);
                }

                const bool increasing = (activeStages > prevStages);
                for (int n = 0; n < len; ++n)
                {
                    if (xfadeRemaining > 0)
                    {
                        const double p = 1.0 - (static_cast<double>(xfadeRemaining) / static_cast<double>(xfadeTotal));
                        const double w = 0.5 * (1.0 - std::cos(juce::MathConstants<double>::pi * p));
                        const Vec2d prevSample = increasing ? tapBuf[n] : wetBuf[n];
                        const Vec2d nextSample = increasing ? wetBuf[n] : tapBuf[n];
                        const Vec2d vw = Vec2d::splat(w);
                        const Vec2d v1m = Vec2d::splat(1.0 - w);
                        wetBuf[n] = prevSample * v1m + nextSample * vw;
                        --xfadeRemaining;
                    }
                    else
                    {
                        wetBuf[n] = increasing ? wetBuf[n] : tapBuf[n];
                    }
                }
            }
            else if (activeStages > 0)
            {
                if (isModulating) bank.processRangeRamped(wetBuf, len, 0, activeStages, cStart, cDelta);
                else              bank.processRangeStatic(wetBuf, len, 0, activeStages, cStart);
            }

            // 5. 出力ゲイン・Dry/Wet ミックス・0 dBFS セーフティクリッパー
            const bool doClip = safetyClipOn;
            for (int n = 0; n < len; ++n)
            {
                const double gOut = gainSmoother.getNextValue();
                const double mix  = mixSmoother.getNextValue();
                const double dry  = 1.0 - mix;

                double outL = dryBuf[n].getL() * dry + wetBuf[n].getL() * gOut * mix;
                double outR = (chR != nullptr)
                    ? (dryBuf[n].getR() * dry + wetBuf[n].getR() * gOut * mix)
                    : 0.0;

                if (doClip)
                {
                    outL = applySafetyClip(outL);
                    if (chR != nullptr)
                        outR = applySafetyClip(outR);
                }

                chL[offset + n] = static_cast<float>(outL);
                if (chR != nullptr)
                    chR[offset + n] = static_cast<float>(outR);
            }

            offset += len;
        }
    }

    // --- AudioEffect 共通インターフェース ---
    juce::String getName() const override { return "AP_Filter"; }
    TargetRoute getTargetRoute() const noexcept override { return targetRoute; }
    void setTargetRoute(TargetRoute newRoute) noexcept override { targetRoute = newRoute; }
    bool isActive() const noexcept override { return active; }
    void setActive(bool shouldBeActive) noexcept override { active = shouldBeActive; }
    void setMix(float newMix) noexcept override { mixAmount = std::clamp(newMix, 0.0f, 1.0f); }
    float getMix() const noexcept override { return mixAmount; }

    void setIndexedParameter(int index, float value) noexcept override
    {
        if (index == 0) setFrequency(value);
        else if (index == 1) setAmount(static_cast<int>(std::round(value)));
        else if (index == 2) setPinch(value);
        else if (index == 3) setCascadeMode(static_cast<int>(std::round(value)));
        else if (index == 4) setOutputGainDb(value);
        else if (index == 5) setSafetyClip(value >= 0.5f);
        else if (index == 6) setMix(value);
    }

    float getIndexedParameter(int index) const noexcept override
    {
        if (index == 0) return frequencyHz;
        if (index == 1) return static_cast<float>(amountBase);
        if (index == 2) return pinchQ;
        if (index == 3) return static_cast<float>(cascadeMode);
        if (index == 4) return outputGainDb;
        if (index == 5) return safetyClipOn ? 1.0f : 0.0f;
        if (index == 6) return mixAmount;
        return 0.0f;
    }

private:
    class CytomicSVFBank final
    {
    public:
        void resetAll() noexcept { resetRange(0, MaxStages); }

        void resetRange(int startStage, int endStage) noexcept
        {
            const int s0 = std::clamp(startStage, 0, MaxStages);
            const int s1 = std::clamp(endStage, s0, MaxStages);
            for (int s = s0; s < s1; ++s)
            {
                ic1[static_cast<size_t>(s)] = Vec2d{};
                ic2[static_cast<size_t>(s)] = Vec2d{};
            }
        }

        // Static Fast Path: サブブロック内定数係数 + 4段レジスタタイリング
        void processRangeStatic(Vec2d* ANATOMY_RESTRICT buf, int len,
                                int startStage, int endStage,
                                const SVFCoeffs& c) noexcept
        {
            const Vec2d va1  = Vec2d::splat(c.a1);
            const Vec2d va2  = Vec2d::splat(c.a2);
            const Vec2d va3  = Vec2d::splat(c.a3);
            const Vec2d vk2  = Vec2d::splat(c.k2);
            const Vec2d vtwo = Vec2d::splat(2.0);

            int s = startStage;
            for (; s + 3 < endStage; s += 4)
            {
                const size_t su = static_cast<size_t>(s);
                Vec2d c1_0 = ic1[su],     c2_0 = ic2[su];
                Vec2d c1_1 = ic1[su + 1], c2_1 = ic2[su + 1];
                Vec2d c1_2 = ic1[su + 2], c2_2 = ic2[su + 2];
                Vec2d c1_3 = ic1[su + 3], c2_3 = ic2[su + 3];

                for (int n = 0; n < len; ++n)
                {
                    Vec2d v0 = buf[n];
                    tickStage(v0, c1_0, c2_0, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_1, c2_1, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_2, c2_2, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_3, c2_3, va1, va2, va3, vk2, vtwo);
                    buf[n] = v0;
                }

                ic1[su]     = c1_0; ic2[su]     = c2_0;
                ic1[su + 1] = c1_1; ic2[su + 1] = c2_1;
                ic1[su + 2] = c1_2; ic2[su + 2] = c2_2;
                ic1[su + 3] = c1_3; ic2[su + 3] = c2_3;
            }

            for (; s < endStage; ++s)
            {
                const size_t su = static_cast<size_t>(s);
                Vec2d c1 = ic1[su], c2 = ic2[su];
                for (int n = 0; n < len; ++n)
                    tickStage(buf[n], c1, c2, va1, va2, va3, vk2, vtwo);
                ic1[su] = c1; ic2[su] = c2;
            }
        }

        // Dynamic Path: 32サンプル内線形係数ランプ + 4段レジスタタイリング
        void processRangeRamped(Vec2d* ANATOMY_RESTRICT buf, int len,
                                int startStage, int endStage,
                                const SVFCoeffs& cStart, const SVFCoeffs& cDelta) noexcept
        {
            const Vec2d vtwo = Vec2d::splat(2.0);
            const Vec2d da1  = Vec2d::splat(cDelta.a1);
            const Vec2d da2  = Vec2d::splat(cDelta.a2);
            const Vec2d da3  = Vec2d::splat(cDelta.a3);
            const Vec2d dk2  = Vec2d::splat(cDelta.k2);

            int s = startStage;
            for (; s + 3 < endStage; s += 4)
            {
                const size_t su = static_cast<size_t>(s);
                Vec2d c1_0 = ic1[su],     c2_0 = ic2[su];
                Vec2d c1_1 = ic1[su + 1], c2_1 = ic2[su + 1];
                Vec2d c1_2 = ic1[su + 2], c2_2 = ic2[su + 2];
                Vec2d c1_3 = ic1[su + 3], c2_3 = ic2[su + 3];

                Vec2d va1 = Vec2d::splat(cStart.a1);
                Vec2d va2 = Vec2d::splat(cStart.a2);
                Vec2d va3 = Vec2d::splat(cStart.a3);
                Vec2d vk2 = Vec2d::splat(cStart.k2);

                for (int n = 0; n < len; ++n)
                {
                    va1 = va1 + da1; va2 = va2 + da2; va3 = va3 + da3; vk2 = vk2 + dk2;
                    Vec2d v0 = buf[n];
                    tickStage(v0, c1_0, c2_0, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_1, c2_1, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_2, c2_2, va1, va2, va3, vk2, vtwo);
                    tickStage(v0, c1_3, c2_3, va1, va2, va3, vk2, vtwo);
                    buf[n] = v0;
                }

                ic1[su]     = c1_0; ic2[su]     = c2_0;
                ic1[su + 1] = c1_1; ic2[su + 1] = c2_1;
                ic1[su + 2] = c1_2; ic2[su + 2] = c2_2;
                ic1[su + 3] = c1_3; ic2[su + 3] = c2_3;
            }

            for (; s < endStage; ++s)
            {
                const size_t su = static_cast<size_t>(s);
                Vec2d c1 = ic1[su], c2 = ic2[su];
                Vec2d va1 = Vec2d::splat(cStart.a1);
                Vec2d va2 = Vec2d::splat(cStart.a2);
                Vec2d va3 = Vec2d::splat(cStart.a3);
                Vec2d vk2 = Vec2d::splat(cStart.k2);

                for (int n = 0; n < len; ++n)
                {
                    va1 = va1 + da1; va2 = va2 + da2; va3 = va3 + da3; vk2 = vk2 + dk2;
                    tickStage(buf[n], c1, c2, va1, va2, va3, vk2, vtwo);
                }

                ic1[su] = c1; ic2[su] = c2;
            }
        }

    private:
        // Andrew Simper Cytomic TPT-SVF 並列境界形 (v1 と v2 を FMA 並列実行)
        static inline void tickStage(Vec2d& v0, Vec2d& c1, Vec2d& c2,
                                     Vec2d a1, Vec2d a2, Vec2d a3,
                                     Vec2d k2, Vec2d two) noexcept
        {
            const Vec2d v3 = v0 - c2;
            const Vec2d v1 = Vec2d::fmadd(c1, a1, v3 * a2);
            const Vec2d v2 = Vec2d::fmadd(v3, a3, Vec2d::fmadd(c1, a2, c2));
            c1 = Vec2d::fmsub(v1, two, c1);
            c2 = Vec2d::fmsub(v2, two, c2);
            v0 = Vec2d::fnmadd(v1, k2, v0);
        }

        alignas(32) std::array<Vec2d, MaxStages> ic1{};
        alignas(32) std::array<Vec2d, MaxStages> ic2{};
    };

    // 0.95 まで完全リニア透過、0.95..0.999 の間だけ滑らかに 0 dBFS 未満へ制限する透明セーフティクリッパー
    static inline double applySafetyClip(double x) noexcept
    {
        if (!std::isfinite(x)) return 0.0;
        const double ax = std::abs(x);
        constexpr double kKnee = 0.95;
        constexpr double kHead = 0.049;
        if (ax <= kKnee) return x;
        const double over = (ax - kKnee) / kHead;
        const double shaped = kKnee + kHead * std::tanh(over);
        return (x >= 0.0) ? shaped : -shaped;
    }

    inline int computeTargetStages() const noexcept
    {
        return std::clamp(amountBase * modeIndexToMultiplier(cascadeMode), 0, MaxStages);
    }

    CytomicSVFBank bank;
    SVFCoeffs currentCoeffs;
    double cachedCoeffFc = -1.0;
    double cachedCoeffQ  = -1.0;
    double cachedCoeffSr = -1.0;

    double currentSampleRate = 44100.0;
    TargetRoute targetRoute = TargetRoute::FullMix;
    bool active = false;

    float frequencyHz  = 200.0f;
    int   amountBase   = 8;
    float pinchQ       = 0.707f;
    int   cascadeMode  = 0;     // 0=x1, 1=x2, 2=x4
    float outputGainDb = 0.0f;
    bool  safetyClipOn = true;
    float mixAmount    = 1.0f;  // デフォルト 100% (完全オールパス)

    int activeStages   = 8;
    int prevStages     = 8;
    int xfadeRemaining = 0;
    int xfadeTotal     = 0;

    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Multiplicative> freqSmoother{ 200.0 };
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Multiplicative> qSmoother{ 0.707 };
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear>         gainSmoother{ 1.0 };
    juce::SmoothedValue<double, juce::ValueSmoothingTypes::Linear>         mixSmoother{ 1.0 };
};
