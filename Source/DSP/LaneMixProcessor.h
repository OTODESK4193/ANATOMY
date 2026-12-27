// ==========================================
// File: LaneMixProcessor.h
// ANATOMY Phase 2: 各ソースレーン専用ミキシング段 (RT安全・ゼロアロケーション)
// - 12dB/oct TPT-SVF HPF / LPF (極値で完全バイパス)
// - M/S ステレオ幅 (0%=モノラル, 100%=バイパス, 200%=ワイド)
// - 0dB センターユニティ Balance Pan (C で完全バイパス)
// - Ø 位相反転 (-1.0f 乗算)
// - バッファ反転ヘルパー (SharedSampleData 生成時・オフラインレンダ時用)
// ==========================================
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <cmath>
#include <algorithm>

class LaneMixProcessor
{
public:
    static constexpr float kHpfBypassHz = 21.0f;
    static constexpr float kLpfBypassHz = 19900.0f;
    static constexpr float kHalfPi      = 1.5707963267948966f;

    struct Params
    {
        float pan      = 0.0f;     // -1.0 (L) .. 0.0 (C) .. +1.0 (R)
        float width    = 1.0f;     // 0.0 (Mono) .. 1.0 (Unity) .. 2.0 (Wide)
        float hpfHz    = 20.0f;    // <= 21.0 => bypass
        float lpfHz    = 20000.0f; // >= 19900.0 => bypass
        bool  phaseInv = false;
    };

    void prepare(double sampleRate, int maxBlockSize)
    {
        sr = (sampleRate > 1.0) ? sampleRate : 44100.0;
        juce::dsp::ProcessSpec spec { sr, static_cast<juce::uint32>(std::max(1, maxBlockSize)), 2 };

        hpf.prepare(spec);
        hpf.setType(juce::dsp::StateVariableTPTFilterType::highpass);
        hpf.setResonance(0.70710678f);
        hpf.setCutoffFrequency(20.0f);
        hpf.reset();

        lpf.prepare(spec);
        lpf.setType(juce::dsp::StateVariableTPTFilterType::lowpass);
        lpf.setResonance(0.70710678f);
        lpf.setCutoffFrequency(static_cast<float>(std::min(20000.0, sr * 0.45)));
        lpf.reset();

        smoothPanL.reset(sr, 0.005);
        smoothPanR.reset(sr, 0.005);
        smoothWidth.reset(sr, 0.005);
        smoothPanL.setCurrentAndTargetValue(1.0f);
        smoothPanR.setCurrentAndTargetValue(1.0f);
        smoothWidth.setCurrentAndTargetValue(1.0f);

        wasHpfActive = false;
        wasLpfActive = false;
        lastHpfHz = 20.0f;
        lastLpfHz = 20000.0f;
    }

    void reset() noexcept
    {
        hpf.reset();
        lpf.reset();
        wasHpfActive = false;
        wasLpfActive = false;
    }

    void processInPlace(juce::AudioBuffer<float>& buffer, const Params& p, bool snapSmoothers = false) noexcept
    {
        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        if (numSamples <= 0 || numChannels <= 0) return;

        const float maxCut = static_cast<float>(std::min(20000.0, sr * 0.45));
        const bool hpfOn = (p.hpfHz > kHpfBypassHz);
        const bool lpfOn = (p.lpfHz < kLpfBypassHz) && (p.lpfHz < maxCut - 10.0f);

        const float clampedPan = juce::jlimit(-1.0f, 1.0f, p.pan);
        const float targetPanL = (clampedPan <= 0.0f) ? 1.0f : std::cos(clampedPan * kHalfPi);
        const float targetPanR = (clampedPan >= 0.0f) ? 1.0f : std::cos(-clampedPan * kHalfPi);
        const float targetWid  = juce::jlimit(0.0f, 2.0f, p.width);

        if (snapSmoothers)
        {
            smoothPanL.setCurrentAndTargetValue(targetPanL);
            smoothPanR.setCurrentAndTargetValue(targetPanR);
            smoothWidth.setCurrentAndTargetValue(targetWid);
        }
        else
        {
            smoothPanL.setTargetValue(targetPanL);
            smoothPanR.setTargetValue(targetPanR);
            smoothWidth.setTargetValue(targetWid);
        }

        const bool widthActive = (std::abs(targetWid - 1.0f) > 1.0e-3f) || smoothWidth.isSmoothing();
        const bool panActive   = (std::abs(clampedPan) > 1.0e-3f) || smoothPanL.isSmoothing() || smoothPanR.isSmoothing();

        // 既定値 (全バイパス) 時は一切計算せずビット一致で返す
        if (!hpfOn && !lpfOn && !widthActive && !panActive && !p.phaseInv)
        {
            wasHpfActive = false;
            wasLpfActive = false;
            return;
        }

        if (hpfOn)
        {
            const float fc = juce::jlimit(20.0f, maxCut, p.hpfHz);
            if (!wasHpfActive) { hpf.reset(); lastHpfHz = -1.0f; }
            if (std::abs(fc - lastHpfHz) > 0.1f)
            {
                hpf.setCutoffFrequency(fc);
                lastHpfHz = fc;
            }
            wasHpfActive = true;
        }
        else
        {
            wasHpfActive = false;
        }

        if (lpfOn)
        {
            const float fc = juce::jlimit(20.0f, maxCut, p.lpfHz);
            if (!wasLpfActive) { lpf.reset(); lastLpfHz = -1.0f; }
            if (std::abs(fc - lastLpfHz) > 0.1f)
            {
                lpf.setCutoffFrequency(fc);
                lastLpfHz = fc;
            }
            wasLpfActive = true;
        }
        else
        {
            wasLpfActive = false;
        }

        const float polarity = p.phaseInv ? -1.0f : 1.0f;
        float* ptrL = buffer.getWritePointer(0);
        float* ptrR = (numChannels > 1) ? buffer.getWritePointer(1) : nullptr;

        for (int i = 0; i < numSamples; ++i)
        {
            float l = ptrL[i];
            float r = (ptrR != nullptr) ? ptrR[i] : l;

            if (hpfOn)
            {
                l = hpf.processSample(0, l);
                if (ptrR != nullptr) r = hpf.processSample(1, r);
            }
            if (lpfOn)
            {
                l = lpf.processSample(0, l);
                if (ptrR != nullptr) r = lpf.processSample(1, r);
            }

            const float w  = smoothWidth.getNextValue();
            if (ptrR != nullptr && widthActive)
            {
                const float mid  = 0.5f * (l + r);
                const float side = 0.5f * (l - r) * w;
                l = mid + side;
                r = mid - side;
            }

            const float gL = smoothPanL.getNextValue() * polarity;
            const float gR = smoothPanR.getNextValue() * polarity;
            ptrL[i] = l * gL;
            if (ptrR != nullptr)
                ptrR[i] = r * gR;
        }
    }

    static void reverseBufferInPlace(juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        if (numSamples <= 1 || numChannels <= 0) return;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            float* data = buffer.getWritePointer(ch);
            std::reverse(data, data + numSamples);
        }
    }

    // UI の [MAIN|MIX] タブ上インジケータ LED 判定用
    static bool isMixNonDefault(float pan, float width, float hpfHz, float lpfHz,
                                bool rev, bool phaseInv) noexcept
    {
        return (std::abs(pan) > 0.005f)
            || (std::abs(width - 1.0f) > 0.005f)
            || (hpfHz > kHpfBypassHz)
            || (lpfHz < kLpfBypassHz)
            || rev
            || phaseInv;
    }

private:
    double sr = 44100.0;
    juce::dsp::StateVariableTPTFilter<float> hpf;
    juce::dsp::StateVariableTPTFilter<float> lpf;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothPanL  { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothPanR  { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothWidth { 1.0f };
    bool  wasHpfActive = false;
    bool  wasLpfActive = false;
    float lastHpfHz    = 20.0f;
    float lastLpfHz    = 20000.0f;
};
