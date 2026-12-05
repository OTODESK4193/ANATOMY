#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "HpssSeparator.h"

/**
 * SharedSampleData (V1.3.0 Immutable Stereo Snapshot)
 *
 * オーディオスレッドがロック一切なしでステレオ分離済み・カスタム差し替え済み・
 * Before原音バッファを安全に読み出すためのイミュータブルスナップショット。
 */
class SharedSampleData : public juce::ReferenceCountedObject
{
public:
    using Ptr = juce::ReferenceCountedObjectPtr<SharedSampleData>;

    SharedSampleData(juce::AudioBuffer<float>&& activeTransToUse,
                     juce::AudioBuffer<float>&& activeTonalToUse,
                     juce::AudioBuffer<float>&& activeLayerToUse,
                     juce::AudioBuffer<float>&& origTransToUse,
                     juce::AudioBuffer<float>&& origTonalToUse,
                     juce::AudioBuffer<float>&& rawInputToUse,
                     bool customTransLoaded,
                     bool customTonalLoaded,
                     bool customLayerLoaded,
                     double baseSampleRate,
                     double transSr,
                     double tonalSr,
                     double layerSr,
                     SeparationMode modeUsed,
                     bool transBaked = false,
                     bool tonalBaked = false,
                     bool layerBaked = false)
        : transBuffer(std::move(activeTransToUse)),
          tonalBuffer(std::move(activeTonalToUse)),
          layerBuffer(std::move(activeLayerToUse)),
          origTransBuffer(std::move(origTransToUse)),
          origTonalBuffer(std::move(origTonalToUse)),
          rawInputBuffer(std::move(rawInputToUse)),
          hasCustomTrans(customTransLoaded),
          hasCustomTonal(customTonalLoaded),
          hasCustomLayer(customLayerLoaded),
          originalSampleRate(baseSampleRate > 0.0 ? baseSampleRate : 44100.0),
          transSampleRate(transSr > 0.0 ? transSr : originalSampleRate),
          tonalSampleRate(tonalSr > 0.0 ? tonalSr : originalSampleRate),
          layerSampleRate(layerSr > 0.0 ? layerSr : originalSampleRate),
          separationMode(modeUsed),
          transPitchBaked(transBaked),
          tonalPitchBaked(tonalBaked),
          layerPitchBaked(layerBaked)
    {
    }

    ~SharedSampleData() override = default;

    const juce::AudioBuffer<float>& getClickBuffer() const noexcept { return transBuffer; }
    const juce::AudioBuffer<float>& getSustainBuffer() const noexcept { return tonalBuffer; }
    const juce::AudioBuffer<float>& getLayerBuffer() const noexcept { return layerBuffer; }

    const juce::AudioBuffer<float>& getOrigTransBuffer() const noexcept { return origTransBuffer; }
    const juce::AudioBuffer<float>& getOrigTonalBuffer() const noexcept { return origTonalBuffer; }
    const juce::AudioBuffer<float>& getRawInputBuffer() const noexcept { return rawInputBuffer; }

    bool isCustomTrans() const noexcept { return hasCustomTrans; }
    bool isCustomTonal() const noexcept { return hasCustomTonal; }
    bool isCustomLayer() const noexcept { return hasCustomLayer; }

    double getSampleRate() const noexcept { return originalSampleRate; }
    double getTransSampleRate() const noexcept { return transSampleRate; }
    double getTonalSampleRate() const noexcept { return tonalSampleRate; }
    double getLayerSampleRate() const noexcept { return layerSampleRate; }
    SeparationMode getSeparationMode() const noexcept { return separationMode; }

    bool isTransPitchBaked() const noexcept { return transPitchBaked; }
    bool isTonalPitchBaked() const noexcept { return tonalPitchBaked; }
    bool isLayerPitchBaked() const noexcept { return layerPitchBaked; }

private:
    juce::AudioBuffer<float> transBuffer;
    juce::AudioBuffer<float> tonalBuffer;
    juce::AudioBuffer<float> layerBuffer;
    juce::AudioBuffer<float> origTransBuffer;
    juce::AudioBuffer<float> origTonalBuffer;
    juce::AudioBuffer<float> rawInputBuffer;

    bool hasCustomTrans = false;
    bool hasCustomTonal = false;
    bool hasCustomLayer = false;

    double originalSampleRate = 44100.0;
    double transSampleRate = 44100.0;
    double tonalSampleRate = 44100.0;
    double layerSampleRate = 44100.0;
    SeparationMode separationMode = SeparationMode::TimeDomain;

    bool transPitchBaked = false;
    bool tonalPitchBaked = false;
    bool layerPitchBaked = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SharedSampleData)
};
