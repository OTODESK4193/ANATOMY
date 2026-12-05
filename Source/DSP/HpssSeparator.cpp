#include "HpssSeparator.h"
#include "Hybrid4DSeparator.h"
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
// Hybrid 4D Mode: 4軸物理量 × 3スケールカスケード減算 + TKEO プリリンギング消去
// ==============================================================================
void HpssSeparator::performHybrid4DSeparation(
    const juce::AudioBuffer<float>& input,
    juce::AudioBuffer<float>& trans,
    juce::AudioBuffer<float>& tonal,
    const SeparationParams& params,
    juce::Thread* callingThread)
{
    Hybrid4DSeparator engine;
    SeparationProfile prof;
    engine.separate(input, currentSampleRate, params, trans, tonal, prof, progress, callingThread);

    if (callingThread != nullptr && callingThread->threadShouldExit())
        return;

    profileOneShot.store(prof.oneShotScore, std::memory_order_relaxed);
    profilePolyphonic.store(prof.polyphonicScore, std::memory_order_relaxed);
    profilePitchSweep.store(prof.pitchSweepScore, std::memory_order_relaxed);
    profileValid.store(prof.valid, std::memory_order_release);
}
