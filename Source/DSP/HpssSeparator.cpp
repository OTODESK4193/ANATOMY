#include "HpssSeparator.h"
#include <cmath>
#include <algorithm>
#include <vector>

void HpssSeparator::performSeparation(
    const juce::AudioBuffer<float>& input,
    juce::AudioBuffer<float>& trans,
    juce::AudioBuffer<float>& tonal,
    const SeparationParams& params,
    juce::Thread* callingThread)
{
    if (params.mode == SeparationMode::Hybrid4D)
    {
        performHybrid4DSeparation(input, trans, tonal, params, callingThread);
    }
    else
    {
        profileValid.store(false, std::memory_order_release);
        performTimeDomainSeparation(input, trans, tonal, params.clickHoldMs, params.sustainFadeMs, callingThread);
    }
}

// ==============================================================================
// Classic Mode: cos^2 クロスフェード分離エンジン (Time-Domain)
// ==============================================================================
void HpssSeparator::performTimeDomainSeparation(
    const juce::AudioBuffer<float>& input,
    juce::AudioBuffer<float>& trans,
    juce::AudioBuffer<float>& tonal,
    float clickHoldMs,
    float sustainFadeMs,
    juce::Thread* callingThread)
{
    progress.store(0.0f, std::memory_order_relaxed);
    const int numSamples = input.getNumSamples();
    const int numChannels = input.getNumChannels();

    trans.setSize(numChannels, numSamples, false, false, true);
    tonal.setSize(numChannels, numSamples, false, false, true);
    trans.clear();
    tonal.clear();

    if (numSamples <= 0 || numChannels <= 0)
    {
        progress.store(1.0f, std::memory_order_relaxed);
        return;
    }

    const double sr = (currentSampleRate > 0.0) ? currentSampleRate : 44100.0;
    const int holdSamples = static_cast<int>((clickHoldMs / 1000.0) * sr);
    const int fadeSamples = std::max(1, static_cast<int>((sustainFadeMs / 1000.0) * sr));
    const int fadeEnd     = holdSamples + fadeSamples;

    for (int i = 0; i < numSamples; ++i)
    {
        if ((i & 0xFFF) == 0 && callingThread != nullptr && callingThread->threadShouldExit())
            return;

        if (i < holdSamples)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                trans.setSample(ch, i, input.getSample(ch, i));
        }
        else if (i < fadeEnd)
        {
            const float progress01 = static_cast<float>(i - holdSamples) / static_cast<float>(fadeSamples);
            const float angle = progress01 * juce::MathConstants<float>::halfPi;
            const float wClick = std::cos(angle);
            const float wClickSq = wClick * wClick;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float sample = input.getSample(ch, i);
                trans.setSample(ch, i, sample * wClickSq);
                tonal.setSample(ch, i, sample * (1.0f - wClickSq));
            }
        }
        else
        {
            for (int ch = 0; ch < numChannels; ++ch)
                tonal.setSample(ch, i, input.getSample(ch, i));
        }

        if ((i & 0x1FFF) == 0)
            progress.store(static_cast<float>(i) / static_cast<float>(numSamples), std::memory_order_relaxed);
    }

    progress.store(1.0f, std::memory_order_relaxed);
}

// ==============================================================================
// Hybrid 4D Mode: Step 1 基盤スタブ（Step 3 にて Stage 0〜5 の本実装へ差し替え）
// 現在は非因果 Fast/Slow 対数エンベロープ差分で全長トランジェントを抽出し、
// tonal = input - trans で完全再構成 (Null テスト通過) と全長再生パイプラインを検証する。
// ==============================================================================
void HpssSeparator::performHybrid4DSeparation(
    const juce::AudioBuffer<float>& input,
    juce::AudioBuffer<float>& trans,
    juce::AudioBuffer<float>& tonal,
    const SeparationParams& params,
    juce::Thread* callingThread)
{
    progress.store(0.0f, std::memory_order_relaxed);
    const int numSamples = input.getNumSamples();
    const int numChannels = input.getNumChannels();

    trans.setSize(numChannels, numSamples, false, false, true);
    tonal.setSize(numChannels, numSamples, false, false, true);
    trans.clear();
    tonal.clear();

    if (numSamples <= 0 || numChannels <= 0)
    {
        progress.store(1.0f, std::memory_order_relaxed);
        return;
    }

    const double sr = (currentSampleRate > 0.0) ? currentSampleRate : 44100.0;

    // 簡易プロファイル算出 (Step 3 で完全な Stage 0 スキャナへ置換)
    const double durSec = static_cast<double>(numSamples) / sr;
    const float oneShotEst = juce::jlimit(0.0f, 1.0f, static_cast<float>(1.0 - (durSec - 0.5) / 2.5));
    profileOneShot.store(oneShotEst, std::memory_order_relaxed);
    profilePolyphonic.store(0.0f, std::memory_order_relaxed);
    profilePitchSweep.store(0.0f, std::memory_order_relaxed);
    profileValid.store(true, std::memory_order_release);

    // モノラルエネルギー系列
    std::vector<float> envFast(static_cast<size_t>(numSamples), 0.0f);
    std::vector<float> envSlow(static_cast<size_t>(numSamples), 0.0f);

    const float fastCoeff = std::exp(-1.0f / static_cast<float>(std::max(1.0, (0.0015 + (1.0f - params.tightness) * 0.003) * sr)));
    const float slowCoeff = std::exp(-1.0f / static_cast<float>(std::max(1.0, (0.025  + (1.0f - params.tightness) * 0.035) * sr)));

    float fState = 0.0f;
    float sState = 0.0f;
    const float* ch0 = input.getReadPointer(0);
    const float* ch1 = (numChannels > 1) ? input.getReadPointer(1) : ch0;

    for (int i = 0; i < numSamples; ++i)
    {
        if ((i & 0xFFF) == 0 && callingThread != nullptr && callingThread->threadShouldExit())
            return;

        const float mono = 0.5f * (std::abs(ch0[i]) + std::abs(ch1[i]));
        fState = fastCoeff * fState + (1.0f - fastCoeff) * mono;
        sState = slowCoeff * sState + (1.0f - slowCoeff) * mono;
        envFast[static_cast<size_t>(i)] = fState;
        envSlow[static_cast<size_t>(i)] = sState;
    }

    progress.store(0.5f, std::memory_order_relaxed);

    // 非因果ソフトマスク (split / focus / noise 連動プレビュー)
    const float biasOffset = params.splitBalance * 1.2f + params.noiseBias * 0.35f;
    const float contrast   = 1.5f + params.focusSharpness * 6.5f;

    for (int i = 0; i < numSamples; ++i)
    {
        if ((i & 0xFFF) == 0 && callingThread != nullptr && callingThread->threadShouldExit())
            return;

        const float eF = envFast[static_cast<size_t>(i)] + 1e-6f;
        const float eS = envSlow[static_cast<size_t>(i)] + 1e-6f;
        const float logRatio = std::log(eF / eS) + biasOffset;
        const float mask = 1.0f / (1.0f + std::exp(-contrast * (logRatio - 0.35f)));

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float x = input.getSample(ch, i);
            const float xp = x * mask;
            trans.setSample(ch, i, xp);
            tonal.setSample(ch, i, x - xp); // 完全再構成保証
        }

        if ((i & 0x1FFF) == 0)
            progress.store(0.5f + 0.5f * static_cast<float>(i) / static_cast<float>(numSamples), std::memory_order_relaxed);
    }

    progress.store(1.0f, std::memory_order_relaxed);
}
