#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "SharedSampleData.h"
#include <atomic>
#include <vector>

class AnatomyAudioProcessor;

/**
 * OfflineMixRenderer (Phase 3-4 Realtime Update Edition)
 * エフェクトやピッチ、トリミングに完全追従し、FullMixだけでなく、
 * 加工済みのTransientおよびTonalバッファも完全並列で脳内レンダリングするバックグラウンドコア。
 */
class OfflineMixRenderer final : public juce::Thread
{
public:
    OfflineMixRenderer(AnatomyAudioProcessor& p)
        : juce::Thread("AnatomyOfflineMixRendererThread"), processor(p)
    {
        triggerFlag.store(false, std::memory_order_release);
    }

    ~OfflineMixRenderer() override
    {
        signalThreadShouldExit();
        notify();
        stopThread(2000);
    }

    void triggerRender() noexcept
    {
        triggerFlag.store(true, std::memory_order_release);
        notify();
    }

    void run() override
    {
        while (!threadShouldExit())
        {
            wait(-1);

            if (threadShouldExit()) break;

            if (triggerFlag.exchange(false, std::memory_order_acq_rel))
            {
                executeRender();
            }
        }
    }

    void clearRenderedResults() noexcept
    {
        triggerFlag.store(false, std::memory_order_release);
        hasNewRender.store(false, std::memory_order_release);
        const juce::ScopedLock sl(renderLock);
        renderedFullMix.setSize(0, 0);
        renderedTransient.setSize(0, 0);
        renderedTonal.setSize(0, 0);
        renderedLayer.setSize(0, 0);
        componentRatios.clear();
    }

    // 💥【仕様拡張】4レーンすべての加工済み（FX適用後）バッファを一括して安全に非同期取得（新レンダ時またはforce=true時に取得）
    bool getRenderedResults(juce::AudioBuffer<float>& destFull,
        juce::AudioBuffer<float>& destTrans,
        juce::AudioBuffer<float>& destTonal,
        juce::AudioBuffer<float>& destLayer,
        std::vector<float>& destRatios,
        bool force = false)
    {
        if (!force && !hasNewRender.exchange(false, std::memory_order_acq_rel))
            return false;

        const juce::ScopedLock sl(renderLock);
        if (renderedFullMix.getNumSamples() == 0 && renderedTransient.getNumSamples() == 0)
            return false;

        destFull.makeCopyOf(renderedFullMix);
        destTrans.makeCopyOf(renderedTransient);
        destTonal.makeCopyOf(renderedTonal);
        destLayer.makeCopyOf(renderedLayer);
        destRatios = componentRatios;
        return true;
    }

private:
    void executeRender();

    AnatomyAudioProcessor& processor;
    juce::CriticalSection renderLock;
    std::atomic<bool> triggerFlag{ false };
    std::atomic<bool> hasNewRender{ false };

    juce::AudioBuffer<float> renderedFullMix;
    juce::AudioBuffer<float> renderedTransient; 
    juce::AudioBuffer<float> renderedTonal;     
    juce::AudioBuffer<float> renderedLayer;     
    std::vector<float> componentRatios;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OfflineMixRenderer)
};