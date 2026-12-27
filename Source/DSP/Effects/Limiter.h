#pragma once

#include "AudioEffect.h"
#include <cmath>
#include <algorithm>
#include <atomic>

/**
 * Limiter / Precision Clipper
 *
 * 1. InGain:
 *    - 信号を Ceiling 値へと力強く突っ込ませるための入力ゲイン（0.0dB 〜 +24.0dB）
 * 2. Limit モード:
 *    - 0アタック・瞬時ピーク捕捉（完全ゼロ・オーバーシュート）
 *    - アダプティブ・リリースによる透明でナチュラルな音圧最大化
 * 3. Clip モード:
 *    - アナログ・ソフトニー・ブリックウォール・クリッパー
 *    - トランジェントの密度とパンチ感を極限まで引き上げるドラム用クリッピング
 * 4. どのような Dry/Wet 比率であっても Ceiling 値（dBFS）を 100% 厳守
 */
class Limiter final : public AudioEffect
{
public:
    Limiter() = default;
    ~Limiter() override = default;

    void prepare(double sr, int) override
    {
        sampleRate = sr;
        updateCoefficients();
    }

    void reset() noexcept override
    {
        envGain = 1.0f;
        meterMaxInDb.store(-60.0f, std::memory_order_relaxed);
        meterMinGrDb.store(0.0f, std::memory_order_relaxed);
    }

    /** UI スレッド用: 前回取得以降の最大入力ピーク(dBFS, InGain前基準)と最大GR(負のdB)を取得してリセット */
    void consumeMeter(float& outInDb, float& outGrDb) noexcept
    {
        outInDb = meterMaxInDb.exchange(-60.0f, std::memory_order_relaxed);
        outGrDb = meterMinGrDb.exchange(0.0f, std::memory_order_relaxed);
    }

    void process(juce::AudioBuffer<float>& buffer) noexcept override
    {
        const float inGainLin = std::pow(10.0f, inputGainDb / 20.0f);
        const float ceiling = std::pow(10.0f, ceilingDb / 20.0f);
        const float mix = currentMix;
        const float rel = releaseCoeff;
        const int mode = currentMode;

        const int numChannels = buffer.getNumChannels();
        const int numSamples  = buffer.getNumSamples();
        float blockMaxRawIn = 0.0f;
        float blockMinGrLin = 1.0f;

        if (mode == 0) // ================= Limit モード (Brickwall Limiter) =================
        {
            for (int i = 0; i < numSamples; ++i)
            {
                // ステレオリンク: InGain 適用後のピーク検出
                float peak = 0.0f;
                float rawPeak = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float absRaw = std::abs(buffer.getReadPointer(ch)[i]);
                    if (absRaw > rawPeak) rawPeak = absRaw;
                    const float absSample = absRaw * inGainLin;
                    if (absSample > peak) peak = absSample;
                }
                if (rawPeak > blockMaxRawIn) blockMaxRawIn = rawPeak;

                // 瞬時ゼロアタック: ピーク超過時は 1 サンプルで瞬時に目標ゲインまで圧縮（オーバーシュート 0）
                float desiredGain = (peak > ceiling && peak > 1.0e-7f) ? (ceiling / peak) : 1.0f;
                if (desiredGain < envGain)
                    envGain = desiredGain;
                else
                    envGain = rel * envGain + (1.0f - rel) * desiredGain;

                if (envGain < blockMinGrLin) blockMinGrLin = envGain;

                // ゲイン適用 + 天井ガード
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    float* data = buffer.getWritePointer(ch);
                    const float rawIn = data[i];
                    const float input = rawIn * inGainLin;
                    float limited = juce::jlimit(-ceiling, ceiling, input * envGain);
                    float outVal = rawIn * (1.0f - mix) + limited * mix;
                    // 確実に Ceiling を超えないことを保証
                    data[i] = juce::jlimit(-ceiling, ceiling, outVal);
                }
            }
        }
        else // ================= Clip モード (C1-Continuous Soft-Knee Precision Clipper) =================
        {
            // kneeThresh: ceiling の 80% からソフトニー開始
            // ceiling で微分値 0.0（傾き水平）かつ振幅 ceiling に滑らかに連続到達
            const float kneeThresh = ceiling * 0.80f;
            const float kneeRange  = ceiling - kneeThresh;
            const float clampLimit = kneeThresh + 2.0f * kneeRange;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* data = buffer.getWritePointer(ch);
                for (int i = 0; i < numSamples; ++i)
                {
                    const float rawIn = data[i];
                    const float absRaw = std::abs(rawIn);
                    if (absRaw > blockMaxRawIn) blockMaxRawIn = absRaw;
                    const float input = rawIn * inGainLin;
                    const float absIn = std::abs(input);
                    float clipped = input;

                    if (absIn > kneeThresh)
                    {
                        const float sign = (input >= 0.0f) ? 1.0f : -1.0f;
                        if (absIn >= clampLimit)
                        {
                            clipped = sign * ceiling;
                        }
                        else
                        {
                            const float diff = absIn - kneeThresh;
                            clipped = sign * (absIn - (diff * diff) / (4.0f * kneeRange));
                        }
                        const float effGr = std::abs(clipped) / std::max(1.0e-7f, absIn);
                        if (effGr < blockMinGrLin) blockMinGrLin = effGr;
                    }

                    float outVal = rawIn * (1.0f - mix) + clipped * mix;
                    // 確実に Ceiling を超えないことを保証
                    data[i] = juce::jlimit(-ceiling, ceiling, outVal);
                }
            }
        }

        const float inDb = (blockMaxRawIn > 1.0e-5f) ? juce::jlimit(-60.0f, 12.0f, 20.0f * std::log10(blockMaxRawIn)) : -60.0f;
        const float grDb = (blockMinGrLin > 1.0e-5f) ? juce::jlimit(-48.0f, 0.0f, 20.0f * std::log10(blockMinGrLin)) : -48.0f;
        float curI = meterMaxInDb.load(std::memory_order_relaxed);
        while (inDb > curI && !meterMaxInDb.compare_exchange_weak(curI, inDb, std::memory_order_relaxed)) {}
        float curG = meterMinGrDb.load(std::memory_order_relaxed);
        while (grDb < curG && !meterMinGrDb.compare_exchange_weak(curG, grDb, std::memory_order_relaxed)) {}
    }

    juce::String getName() const override { return "Limiter"; }
    TargetRoute getTargetRoute() const noexcept override { return route; }
    void setTargetRoute(TargetRoute r) noexcept override { route = r; }

    bool isActive() const noexcept override { return activeState; }
    void setActive(bool shouldBeActive) noexcept override { activeState = shouldBeActive; }

    void setMix(float newMix) noexcept override { currentMix = juce::jlimit(0.0f, 1.0f, newMix); }
    float getMix() const noexcept override { return currentMix; }

    void setInputGain(float db) noexcept { inputGainDb = db; }
    float getInputGain() const noexcept { return inputGainDb; }

    void setCeiling(float db) noexcept { ceilingDb = db; }
    float getCeiling() const noexcept { return ceilingDb; }

    void setMode(int m) noexcept { currentMode = juce::jlimit(0, 1, m); }
    int getMode() const noexcept { return currentMode; }

    float getIndexedParameter(int index) const noexcept override
    {
        if      (index == 0) return getCeiling();
        else if (index == 1) return getMix();
        else if (index == 2) return static_cast<float>(getMode());
        else if (index == 3) return getInputGain();
        return 0.0f;
    }
    void setIndexedParameter(int index, float value) noexcept override
    {
        if      (index == 0) setCeiling(value);
        else if (index == 1) setMix(value);
        else if (index == 2) setMode(static_cast<int>(value));
        else if (index == 3) setInputGain(value);
    }

private:
    void updateCoefficients() noexcept
    {
        // リリース ~40ms: パンピングを抑えた音楽的なゲイン回復
        const float releaseMs = 40.0f;
        releaseCoeff = std::exp(-1.0f / (static_cast<float>(sampleRate) * releaseMs * 0.001f));
    }

    double sampleRate   = 44100.0;
    float  inputGainDb  = 0.0f;   // 0.0dB 〜 +24.0dB (InGain)
    float  ceilingDb    = -0.1f;
    float  currentMix   = 1.0f;
    int    currentMode  = 0;      // 0: Limit, 1: Clip
    float  envGain      = 1.0f;   // エンベロープフォロワー状態
    float  releaseCoeff = 0.0f;

    TargetRoute route = TargetRoute::FullMix;
    bool activeState = false;

    std::atomic<float> meterMaxInDb{ -60.0f };
    std::atomic<float> meterMinGrDb{ 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Limiter)
};