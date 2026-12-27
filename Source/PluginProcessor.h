#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <memory>
#include <atomic>
#include <vector>
#include "DSP/HpssSeparator.h"
#include "DSP/PitchShiftEngine.h"
#include "DSP/SamplerAdsr.h"
#include "DSP/SampleFolderManager.h"
#include "DSP/AuditionPlayer.h"
#include "DSP/SharedSampleData.h"
#include "DSP/VoiceState.h"
#include "DSP/TransientReplacer.h"
#include "DSP/TonalReplacer.h"
#include "DSP/Effects/AudioEffect.h"
#include "DSP/Effects/EffectChain.h"
#include "DSP/Effects/ADAA_Saturation.h"
#include "DSP/Effects/BitCrusher.h"
#include "DSP/Effects/NoiseGenerator.h"
#include "DSP/Effects/OTT_Multiband.h"
#include "DSP/Effects/GlueCompressor.h"
#include "DSP/Effects/Limiter.h"
#include "DSP/Effects/TransientShaper.h"
#include "DSP/Effects/AllPassFilter.h"
#include "DSP/BeforeAfterBypasser.h"
#include "DSP/OfflineMixRenderer.h"
#include "DSP/LaneMixProcessor.h"
#include "DSP/AutoDuckFollower.h"
#include "DSP/PitchAnalyzer.h"

namespace ExportRecordingCore
{
    enum class State { Idle, Request, Recording, PendingWrite, Ready };
    struct Lane {
        std::atomic<State> state{ State::Idle };
        juce::AudioBuffer<float> buffer;
        int writePos = 0;
        int sampleCounter = 0;
        int noteOffSample = 0;
        bool isNoteOffTriggered = false;
        juce::File file;
    };
}

class AnatomyAudioProcessor final : public juce::AudioProcessor,
    public juce::Thread,
    public juce::AudioProcessorValueTreeState::Listener,
    private juce::Timer
{
public:
    ExportRecordingCore::Lane exportLanes[4];
public:
    AnatomyAudioProcessor();
    ~AnatomyAudioProcessor() override;

    void timerCallback() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    void parameterChanged(const juce::String& parameterID, float newValue) override;

    void startSeparation(const juce::AudioBuffer<float>& inputAudio, double sourceSampleRate);
    void run() override;

    void handleAsyncReanalysis();

    bool isCurrentlyProcessing() const { return isThreadRunning() || needsReanalysis.load(std::memory_order_acquire) || hasDebouncedReanalysis.load(std::memory_order_acquire); }
    float getHpssProgress() const { return separator.getProgress(); }

    SeparationMode getSeparationMode() const noexcept
    {
        if (cachedSepMode != nullptr)
        {
            const int idx = juce::roundToInt(cachedSepMode->load(std::memory_order_relaxed));
            if (idx == 2) return SeparationMode::Sampler;
            return (idx == 1) ? SeparationMode::Hybrid4D : SeparationMode::TimeDomain;
        }
        return SeparationMode::Hybrid4D;
    }

    int getSamplerStretchMode() const noexcept
    {
        if (cachedSamplerMode != nullptr)
            return juce::roundToInt(cachedSamplerMode->load(std::memory_order_relaxed));
        return 0; // 0: Repitch, 1: Stretch
    }

    int getSamplerPolyMode() const noexcept
    {
        if (cachedSamplerPolyMode != nullptr)
            return juce::roundToInt(cachedSamplerPolyMode->load(std::memory_order_relaxed));
        return 1; // 0: Mono, 1: Poly (12 voices)
    }

    SeparationMode getLastSeparatedMode() const noexcept
    {
        return static_cast<SeparationMode>(lastSeparatedModeAtomic.load(std::memory_order_acquire));
    }

    bool hasLoadedUserState() const noexcept { return stateLoadedFromHost.load(std::memory_order_acquire); }
    uint64_t getFxLayoutRevision() const noexcept { return fxLayoutRevision.load(std::memory_order_acquire); }

    std::array<int, 6> getLaneSlotLayout(TargetRoute route) const noexcept
    {
        const int ri = (route == TargetRoute::Transient) ? 0
                     : (route == TargetRoute::Tonal)     ? 1
                     : (route == TargetRoute::FullMix)   ? 2 : 3;
        return laneSlotLayout[static_cast<size_t>(ri)];
    }

    void setLaneSlotLayout(TargetRoute route, const std::array<int, 6>& layout) noexcept
    {
        const int ri = (route == TargetRoute::Transient) ? 0
                     : (route == TargetRoute::Tonal)     ? 1
                     : (route == TargetRoute::FullMix)   ? 2 : 3;
        laneSlotLayout[static_cast<size_t>(ri)] = layout;
    }

    void setLaneLocked(int laneIndex, bool locked) noexcept
    {
        if (laneIndex >= 1 && laneIndex <= 3)
            laneLocked[static_cast<size_t>(laneIndex - 1)].store(locked, std::memory_order_release);
    }

    bool isLaneLocked(int laneIndex) const noexcept
    {
        if (laneIndex >= 1 && laneIndex <= 3)
            return laneLocked[static_cast<size_t>(laneIndex - 1)].load(std::memory_order_acquire);
        return false;
    }

    bool isLaneMuted(int laneIndex) const noexcept
    {
        if (laneIndex == 1 && cachedTransMute != nullptr) return cachedTransMute->load(std::memory_order_relaxed) >= 0.5f;
        if (laneIndex == 2 && cachedTonalMute != nullptr) return cachedTonalMute->load(std::memory_order_relaxed) >= 0.5f;
        if (laneIndex == 3 && cachedLayerMute != nullptr) return cachedLayerMute->load(std::memory_order_relaxed) >= 0.5f;
        return false;
    }

    LaneMixProcessor::Params getLaneMixParams(int laneIndex) const noexcept
    {
        LaneMixProcessor::Params p;
        const int idx = laneIndex - 1;
        if (idx < 0 || idx >= 3) return p;
        const auto& m = cachedMix[idx];
        if (m.pan)      p.pan      = m.pan->load(std::memory_order_relaxed);
        if (m.width)    p.width    = m.width->load(std::memory_order_relaxed);
        if (m.hpf)      p.hpfHz    = m.hpf->load(std::memory_order_relaxed);
        if (m.lpf)      p.lpfHz    = m.lpf->load(std::memory_order_relaxed);
        if (m.phaseInv) p.phaseInv = m.phaseInv->load(std::memory_order_relaxed) >= 0.5f;
        return p;
    }

    bool isLaneReversed(int laneIndex) const noexcept
    {
        const int idx = laneIndex - 1;
        if (idx < 0 || idx >= 3 || cachedMix[idx].reverse == nullptr) return false;
        return cachedMix[idx].reverse->load(std::memory_order_relaxed) >= 0.5f;
    }

    bool isLaneMixDirty(int laneIndex) const noexcept
    {
        const auto p = getLaneMixParams(laneIndex);
        const bool baseDirty = LaneMixProcessor::isMixNonDefault(p.pan, p.width, p.hpfHz, p.lpfHz, isLaneReversed(laneIndex), p.phaseInv);
        if (laneIndex == 2)
            return baseDirty || (getTonalDuck() > 0.005f) || (std::abs(getTonalDuckRelMs() - 80.0f) > 1.0f);
        if (laneIndex == 3)
            return baseDirty || (getLayerDuck() > 0.005f) || (std::abs(getLayerDuckRelMs() - 80.0f) > 1.0f);
        return baseDirty;
    }

    float getTonalDuck() const noexcept      { return cachedTonalDuck    ? cachedTonalDuck->load(std::memory_order_relaxed) : 0.0f; }
    float getTonalDuckRelMs() const noexcept { return cachedTonalDuckRel ? cachedTonalDuckRel->load(std::memory_order_relaxed) : 80.0f; }
    float getLayerDuck() const noexcept      { return cachedLayerDuck    ? cachedLayerDuck->load(std::memory_order_relaxed) : 0.0f; }
    float getLayerDuckRelMs() const noexcept { return cachedLayerDuckRel ? cachedLayerDuckRel->load(std::memory_order_relaxed) : 80.0f; }

    bool isSamplerLoopEnabled() const noexcept { return cachedSamplerLoopOn && cachedSamplerLoopOn->load(std::memory_order_relaxed) >= 0.5f; }
    float getSamplerLoopStart() const noexcept { return cachedSamplerLoopStart ? cachedSamplerLoopStart->load(std::memory_order_relaxed) : 0.2f; }
    float getSamplerLoopEnd() const noexcept   { return cachedSamplerLoopEnd ? cachedSamplerLoopEnd->load(std::memory_order_relaxed) : 0.7f; }
    float getSamplerLoopXfade() const noexcept { return cachedSamplerLoopXfade ? cachedSamplerLoopXfade->load(std::memory_order_relaxed) : 0.05f; }
    float getSamplerPitchEnvAmt() const noexcept { return cachedSamplerPitchEnvAmt ? cachedSamplerPitchEnvAmt->load(std::memory_order_relaxed) : 0.0f; }
    float getSamplerPitchEnvDec() const noexcept { return cachedSamplerPitchEnvDec ? cachedSamplerPitchEnvDec->load(std::memory_order_relaxed) : 40.0f; }
    bool getSamplerLoopBoundsMs(double& outRefTotalMs, double& outLsMs, double& outLeMs, double& outXfMs) const noexcept;

    struct SamplerModParams
    {
        float pitchEnvAmtSt  = 0.0f;
        float pitchEnvDecMs  = 40.0f;
        bool  loopOn         = false;
        float loopStartRatio = 0.2f;
        float loopEndRatio   = 0.7f;
        float loopXfadeRatio = 0.05f;
    };

    // Phase 3: PitchAnalyzer (AUTO Root Note & LAYER MATCH)
    PitchAnalyzer::AnalysisResult analyzeSamplerRootNote(juce::String* outSourceTag = nullptr) const;
    int detectSamplerRootNote() const;
    bool matchLayerPitchToReference(float& outShiftSt, juce::String& outSummary);
    bool hasSamplerRootSource() const noexcept;
    bool hasLayerMatchSource() const noexcept;

    // Phase 3: MUTATE (未ロックレーン同時ランダム化 + Undo)
    bool hasMutateUndo() const noexcept { return mutateUndoSnapshot.valid; }
    bool performMutate(juce::AudioFormatManager& fm, bool randPitch, bool randOffset, bool randFilter, bool randPanWidth);
    bool undoLastMutate();

    // --- プラグイン内プリセット保存 / 読込 (軽量参照 & 音声同梱ポータブル選択式) ---
    bool savePresetToFile(const juce::File& file, bool embedAudio);
    bool loadPresetFromFile(const juce::File& file, juce::AudioFormatManager& fm);
    juce::File getCurrentPresetFile() const noexcept { return currentPresetFile; }
    void setCurrentPresetFile(const juce::File& f) noexcept { currentPresetFile = f; }

    // --- 高速非破壊 A/B スナップショット比較 (HPSS 再解析ゼロ・再生中切替可) ---
    void initABSnapshotsIfNeeded();
    void switchABSlot(int targetSlot); // 0=A, 1=B
    void copyABSlot(int srcSlot, int dstSlot);
    int getActiveABSlot() const noexcept { return activeABSlot; }

    void applyDefaultLimiterOnly();

    SeparationProfile getSeparationProfile() const noexcept { return separator.getLastProfile(); }
    SeparationParams buildCurrentSeparationParams() const noexcept;
    uint64_t getSeparationGeneration() const noexcept { return separationGeneration.load(std::memory_order_acquire); }
    void clearAllSamples();

    PitchMode getLanePitchMode(int laneIndex) const noexcept
    {
        if (laneIndex == 1 && cachedTransPitchMode != nullptr)
            return (cachedTransPitchMode->load(std::memory_order_relaxed) >= 0.5f) ? PitchMode::Stretch : PitchMode::Resample;
        if (laneIndex == 2 && cachedTonalPitchMode != nullptr)
            return (cachedTonalPitchMode->load(std::memory_order_relaxed) >= 0.5f) ? PitchMode::Stretch : PitchMode::Resample;
        if (laneIndex == 3 && cachedLayerPitchMode != nullptr)
            return (cachedLayerPitchMode->load(std::memory_order_relaxed) >= 0.5f) ? PitchMode::Stretch : PitchMode::Resample;
        return (laneIndex == 1) ? PitchMode::Resample : PitchMode::Stretch;
    }

    bool isPitchBaking() const noexcept { return pitchBakingActive.load(std::memory_order_acquire); }

    // --- リアルタイム UI テレメトリ (DSP 無変更・lock-free 読み取り専用) ---
    struct LiveTelemetry
    {
        float peakL = 0.0f;
        float peakR = 0.0f;
        float playheadMs[4] = { -1.0f, -1.0f, -1.0f, -1.0f }; // 0:FullMix, 1:Trans, 2:Tonal, 3:Layer
        bool  voiceActive = false;
    };

    LiveTelemetry consumeLiveTelemetry() noexcept
    {
        LiveTelemetry t;
        t.peakL = meterPeakL.exchange(0.0f, std::memory_order_relaxed);
        t.peakR = meterPeakR.exchange(0.0f, std::memory_order_relaxed);
        for (int i = 0; i < 4; ++i)
            t.playheadMs[i] = livePlayheadMs[i].load(std::memory_order_relaxed);
        t.voiceActive = liveVoiceActive.load(std::memory_order_relaxed);
        return t;
    }

    int getSoloMode() const { return currentSoloMode.load(std::memory_order_acquire); }
    void setSoloMode(int mode);

    void getCallbackBuffersSecure(juce::AudioBuffer<float>& transDest, juce::AudioBuffer<float>& tonalDest)
    {
        const juce::ScopedLock sl(lock);
        if (customTransBuffer.getNumSamples() > 0) transDest.makeCopyOf(customTransBuffer);
        else                                       transDest.makeCopyOf(transBufferUI);

        if (customTonalBuffer.getNumSamples() > 0) tonalDest.makeCopyOf(customTonalBuffer);
        else                                       tonalDest.makeCopyOf(tonalBufferUI);
    }

    void updateRouteOrder(TargetRoute route, const std::vector<int>& activeEffectIndices);

    static constexpr int kNumEffects = 8;

    AudioEffect* getTransientPoolInstance(int idx) const noexcept { return (idx >= 0 && idx < kNumEffects) ? transientPool[idx].get() : nullptr; }
    AudioEffect* getTonalPoolInstance(int idx) const noexcept { return (idx >= 0 && idx < kNumEffects) ? tonalPool[idx].get() : nullptr; }
    AudioEffect* getFullMixPoolInstance(int idx) const noexcept { return (idx >= 0 && idx < kNumEffects) ? fullMixPool[idx].get() : nullptr; }
    AudioEffect* getLayerPoolInstance(int idx) const noexcept { return (idx >= 0 && idx < kNumEffects) ? layerPool[idx].get() : nullptr; }

    const std::vector<int>& getEffectOrder(TargetRoute route) const noexcept
    {
        if (route == TargetRoute::Transient) return transEffectOrder;
        if (route == TargetRoute::Tonal)     return tonalEffectOrder;
        if (route == TargetRoute::Layer)     return layerEffectOrder;
        return fullMixEffectOrder;
    }

    BeforeAfterBypasser beforeAfterBypasser;
    OfflineMixRenderer offlineMixRenderer;

    std::atomic<float> fullMixStartOffsetMs{ 0.0f };
    std::atomic<float> fullMixEndOffsetMs{ 0.0f };
    std::atomic<float> fullMixFadeInMs{ 0.0f };
    std::atomic<float> fullMixFadeOutMs{ 0.0f };
    std::atomic<float> fullMixFadeInTension{ 0.0f };
    std::atomic<float> fullMixFadeOutTension{ 0.0f };
    std::atomic<float> transStartOffsetMs{ 0.0f };
    std::atomic<float> transEndOffsetMs{ 0.0f };
    std::atomic<float> tonalStartOffsetMs{ 0.0f };
    std::atomic<float> tonalEndOffsetMs{ 0.0f };
    std::atomic<float> layerStartOffsetMs{ 0.0f };
    std::atomic<float> layerEndOffsetMs{ 0.0f };

    void flushPendingExports();
    juce::File createTemporaryWavForExport(int laneIndex);
    void applyEffectsOffline(juce::AudioBuffer<float>& buffer, TargetRoute route, double sr);
    void setOffsetsFromUI(int laneIndex, float startMs, float endMs, bool triggerRender = true) noexcept;
    void setFadeFromUI(int laneIndex, float inMs, float outMs, float inTension, float outTension, bool triggerRender = true) noexcept;
    void getFadeForUI(int laneIndex, float& inMs, float& outMs, float& inTension, float& outTension) const noexcept;

    void setLaneSolo(int laneIndex, bool isSolo);
    bool isLaneSolo(int laneIndex) const noexcept;

    void storeCustomSampleFromUI(int laneIndex, const juce::AudioBuffer<float>& newBuffer, double sr) noexcept;
    void clearCustomSampleFromUI(int laneIndex) noexcept;

    // 異サンプルレート自動リサンプリング対応のカスタムサンプル読込 (Browse / D&D / ◀▶ / Random 共通)
    bool loadCustomSampleFileFromUI(int laneIndex, const juce::File& file, juce::AudioFormatManager& fm,
                                    juce::AudioBuffer<float>& outBufferForWave, double& outSampleRate);

    SampleFolderManager& getSampleFolderManager() noexcept { return sampleFolderManager; }
    const SampleFolderManager& getSampleFolderManager() const noexcept { return sampleFolderManager; }

    AuditionPlayer& getAuditionPlayer() noexcept { return auditionPlayer; }
    const AuditionPlayer& getAuditionPlayer() const noexcept { return auditionPlayer; }

    juce::File getRandomAudioFile(int laneIndex);
    juce::File getPreviousRandomAudioFile(int laneIndex);

    int snapToZeroCrossing(const juce::AudioBuffer<float>& buffer, int targetSample) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    TransientReplacer customTransientReplacer;
    TonalReplacer customTonalReplacer;
    TonalReplacer customLayerReplacer; // Reusing TonalReplacer logic for Layer

    EffectChain transientChain;
    EffectChain tonalChain;
    EffectChain fullMixChain;
    EffectChain layerChain;

    juce::AudioBuffer<float>& getRawInputBufferForUI() noexcept { return rawInputBuffer; }
    double getFileSampleRate() const noexcept { return fileSampleRate; }

    bool isCustomSampleLoaded(int laneIndex) const noexcept
    {
        if (laneIndex == 1) return customTransBuffer.getNumSamples() > 0;
        if (laneIndex == 2) return customTonalBuffer.getNumSamples() > 0;
        if (laneIndex == 3) return customLayerBuffer.getNumSamples() > 0;
        return false;
    }

    void setCustomSampleName(int laneIndex, const juce::String& name) noexcept
    {
        if (laneIndex >= 0 && laneIndex < 4)
            customSampleNames[laneIndex] = name;
    }

    juce::String getCustomSampleName(int laneIndex) const noexcept
    {
        return (laneIndex >= 0 && laneIndex < 4) ? customSampleNames[laneIndex] : juce::String();
    }

    juce::String customSampleNames[4] = { {}, {}, {}, {} };

    void setLastLoadedFile(int laneIndex, const juce::File& file) noexcept
    {
        if (laneIndex >= 0 && laneIndex < 4)
            lastLoadedFiles[laneIndex] = file;
    }

    juce::File getLastLoadedFile(int laneIndex) const noexcept
    {
        return (laneIndex >= 0 && laneIndex < 4) ? lastLoadedFiles[laneIndex] : juce::File();
    }

    juce::File getNeighborAudioFile(int laneIndex, bool isNext);

    juce::File lastLoadedFiles[4];

private:
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void generateVoiceSample(VoiceState& voice, float& outTransL, float& outTransR, float& outTonalL, float& outTonalR, float& outLayerL, float& outLayerR, float clickHold, float clickCurve, float transScale, float tonalScale, double hostSampleRate, int soloOverride = -1, const SamplerModParams* samplerMod = nullptr) noexcept;

    void updateActiveSampleData();
    void cleanUpGarbageBin();
    void synchronizePoolParameters() noexcept;

    friend class OfflineMixRenderer;

    HpssSeparator separator{ 2048 };
    juce::CriticalSection lock;

    std::atomic<bool> needsReanalysis{ false };
    std::atomic<bool> hasDebouncedReanalysis{ false };
    std::atomic<juce::int64> pendingReanalysisTimeMs{ 0 };
    std::atomic<bool> isAnalysisFinished{ false };
    std::atomic<bool> pendingClearVoices{ false };
    std::atomic<uint64_t> separationGeneration{ 0 };
    SeparationMode lastSeparatedMode = SeparationMode::Hybrid4D;
    std::atomic<int> lastSeparatedModeAtomic{ 1 };
    std::atomic<bool> stateLoadedFromHost{ false };
    std::atomic<uint64_t> fxLayoutRevision{ 0 };
    std::atomic<bool> laneLocked[3] { { false }, { false }, { false } }; // 0=Trans, 1=Tonal, 2=Layer
    std::array<std::array<int, 6>, 4> laneSlotLayout {{
        { -1, -1, -1, -1, -1, -1 }, // 0: Transient
        { -1, -1, -1, -1, -1, -1 }, // 1: Tonal
        { -1, -1, -1, -1, -1,  5 }, // 2: FullMix (既定で S06 に Limiter)
        { -1, -1, -1, -1, -1, -1 }  // 3: Layer
    }};

    struct ABSnapshot
    {
        bool valid = false;
        juce::ValueTree apvtsState;
        std::vector<int> effectOrders[4];
        bool effectActive[4][8] {};
        std::array<std::array<int, 6>, 4> slotLayout {};
        float startMs[4] {}, endMs[4] {};
        float fadeInMs[4] {}, fadeOutMs[4] {}, fadeInTen[4] {}, fadeOutTen[4] {};
        int soloMode = 0;
        bool locked[3] {};
        int lastSepMode = 1;
        double fileSr = 44100.0;
        double customTransSr = 44100.0;
        double customTonalSr = 44100.0;
        double customLayerSr = 44100.0;
        juce::File lastFiles[4];
        juce::String customNames[4];
        juce::AudioBuffer<float> rawBuf;
        juce::AudioBuffer<float> transBuf;
        juce::AudioBuffer<float> tonalBuf;
        juce::AudioBuffer<float> customTransBuf;
        juce::AudioBuffer<float> customTonalBuf;
        juce::AudioBuffer<float> customLayerBuf;
    };
    ABSnapshot abSnapshots[2];
    ABSnapshot mutateUndoSnapshot;
    int activeABSlot = 0;
    juce::File currentPresetFile;

    void captureABSnapshot(ABSnapshot& dst);
    void applyABSnapshot(const ABSnapshot& src);

    double fileSampleRate = 44100.0;
    double customTransSampleRate = 44100.0;
    double customTonalSampleRate = 44100.0;
    double customLayerSampleRate = 44100.0;
    double currentSampleRate = 44100.0;
    float releaseFactor = 0.95f;

    std::atomic<SharedSampleData*> masterSampleData{ nullptr };

    VoiceState activeVoice;
    static constexpr int maxReleasingVoices = 4;
    VoiceState releasingVoices[maxReleasingVoices];

    bool activeIsMuting = false;
    float activeMuteGain = 1.0f;
    bool releasingIsMuting[maxReleasingVoices];
    float releasingMuteGain[maxReleasingVoices];

    std::vector<SharedSampleData*> garbageBin;
    std::vector<EffectChainSnapshot*> fxGarbageBin;

    juce::AudioBuffer<float> transientBlockBuffer;
    juce::AudioBuffer<float> tonalBlockBuffer;
    juce::AudioBuffer<float> layerBlockBuffer;

    juce::AudioBuffer<float> rawInputBuffer;
    juce::AudioBuffer<float> inputBufferThread;
    juce::AudioBuffer<float> transBufferThread;
    juce::AudioBuffer<float> tonalBufferThread;

    juce::AudioBuffer<float> customTransBuffer;
    juce::AudioBuffer<float> customTonalBuffer;
    juce::AudioBuffer<float> customLayerBuffer;

    juce::AudioBuffer<float> transBufferUI;
    juce::AudioBuffer<float> tonalBufferUI;

    std::atomic<int> currentSoloMode{ 0 };

    // ⑥ ジッパーノイズ防止: ミックスゲインのサンプル精度スムージング
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTransGain { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTonalGain { 1.0f };
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLayerGain { 1.0f };

    std::atomic<bool> isSyncingXover{ false };

    std::unique_ptr<AudioEffect> transientPool[kNumEffects];
    std::unique_ptr<AudioEffect> tonalPool[kNumEffects];
    std::unique_ptr<AudioEffect> fullMixPool[kNumEffects];
    std::unique_ptr<AudioEffect> layerPool[kNumEffects];

    // エフェクト処理順を保持（エディタ再構築時にChipBarを復元するため）
    std::vector<int> transEffectOrder;
    std::vector<int> tonalEffectOrder;
    std::vector<int> fullMixEffectOrder;
    std::vector<int> layerEffectOrder;

    // ③ パラメータポインタキャッシュ — processBlock毎のハッシュ検索とdynamic_castを排除
    struct LaneParamCache
    {
        // エフェクト型ポインタ（static_cast済み、所有権なし）
        ADAA_Saturation* sat = nullptr;
        BitCrusher*      bc  = nullptr;
        NoiseGenerator*  ns  = nullptr;
        OTT_Multiband*   ott = nullptr;
        GlueCompressor*  glue = nullptr;
        Limiter*         lim = nullptr;
        TransientShaper* ts  = nullptr;
        AllPassFilter*   apf = nullptr;

        // APVTS パラメータの std::atomic<float>* キャッシュ
        std::atomic<float>* satDrive = nullptr;
        std::atomic<float>* satMix   = nullptr;
        std::atomic<float>* satType  = nullptr;
        std::atomic<float>* satTrim  = nullptr;
        std::atomic<float>* satPre   = nullptr;

        std::atomic<float>* bcBits   = nullptr;
        std::atomic<float>* bcDown   = nullptr;
        std::atomic<float>* bcMix    = nullptr;
        std::atomic<float>* bcJitter = nullptr;

        std::atomic<float>* nsDecay  = nullptr;
        std::atomic<float>* nsMix    = nullptr;
        std::atomic<float>* nsType   = nullptr;
        std::atomic<float>* nsGain   = nullptr;
        std::atomic<float>* nsAttack = nullptr;
        std::atomic<float>* nsBpFreq = nullptr;

        std::atomic<float>* ottDepth      = nullptr;
        std::atomic<float>* ottTime       = nullptr;
        std::atomic<float>* ottLowMidXOver = nullptr;
        std::atomic<float>* ottMidHighXOver = nullptr;
        std::atomic<float>* ottGateFloor  = nullptr;
        std::atomic<float>* ottBandUp[3]   = {};
        std::atomic<float>* ottBandDown[3] = {};
        std::atomic<float>* ottBandGain[3] = {};

        std::atomic<float>* ottPhaseMode     = nullptr;
        std::atomic<float>* ottXoverLink     = nullptr;
        std::atomic<float>* ott2On           = nullptr;
        std::atomic<float>* ott2Depth        = nullptr;
        std::atomic<float>* ott2Time         = nullptr;
        std::atomic<float>* ott2LowMidXOver  = nullptr;
        std::atomic<float>* ott2MidHighXOver = nullptr;
        std::atomic<float>* ott2BandUp[3]    = {};
        std::atomic<float>* ott2BandDown[3]  = {};
        std::atomic<float>* ott2BandGain[3]  = {};

        std::atomic<float>* glueDepth = nullptr;
        std::atomic<float>* glueThr   = nullptr;
        std::atomic<float>* glueRatio = nullptr;
        std::atomic<float>* glueAtk   = nullptr;
        std::atomic<float>* glueRel   = nullptr;
        std::atomic<float>* glueMkp   = nullptr;

        std::atomic<float>* limGain = nullptr;
        std::atomic<float>* limCeil = nullptr;
        std::atomic<float>* limMix  = nullptr;
        std::atomic<float>* limMode = nullptr;
        
        std::atomic<float>* tsAttack  = nullptr;
        std::atomic<float>* tsSustain = nullptr;
        std::atomic<float>* tsMix     = nullptr;

        std::atomic<float>* apFreq    = nullptr;
        std::atomic<float>* apAmount  = nullptr;
        std::atomic<float>* apPinch   = nullptr;
        std::atomic<float>* apMode    = nullptr;
        std::atomic<float>* apGain    = nullptr;
        std::atomic<float>* apClip    = nullptr;
        std::atomic<float>* apMix     = nullptr;
    };

    LaneParamCache cachedLanes[4]; // 0=trans, 1=tonal, 2=full, 3=layer
    std::atomic<float>* cachedSepMode     = nullptr;
    std::atomic<float>* cachedHybridSplit = nullptr;
    std::atomic<float>* cachedHybridFocus = nullptr;
    std::atomic<float>* cachedHybridNoise = nullptr;
    std::atomic<float>* cachedHybridTight = nullptr;
    std::atomic<float>* cachedTransPitchMode = nullptr;
    std::atomic<float>* cachedTonalPitchMode = nullptr;
    std::atomic<float>* cachedLayerPitchMode = nullptr;
    std::atomic<float>* cachedTransMute = nullptr;
    std::atomic<float>* cachedTonalMute = nullptr;
    std::atomic<float>* cachedLayerMute = nullptr;

    struct LaneMixParamPtrs
    {
        std::atomic<float>* pan      = nullptr;
        std::atomic<float>* width    = nullptr;
        std::atomic<float>* hpf      = nullptr;
        std::atomic<float>* lpf      = nullptr;
        std::atomic<float>* reverse  = nullptr;
        std::atomic<float>* phaseInv = nullptr;
    };
    LaneMixParamPtrs cachedMix[3] {}; // 0=trans, 1=tonal, 2=layer
    LaneMixProcessor laneMixProcessors[3];
    AutoDuckFollower autoDuckFollower;
    std::atomic<float>* cachedTonalDuck    = nullptr;
    std::atomic<float>* cachedTonalDuckRel = nullptr;
    std::atomic<float>* cachedLayerDuck    = nullptr;
    std::atomic<float>* cachedLayerDuckRel = nullptr;
    std::atomic<bool> pendingReverseRefresh { false };
    std::atomic<float>* cachedSamplerMode     = nullptr;
    std::atomic<float>* cachedSamplerPolyMode = nullptr;
    std::atomic<float>* cachedSamplerRootNote = nullptr;
    std::atomic<float>* cachedSamplerAtk      = nullptr;
    std::atomic<float>* cachedSamplerDec      = nullptr;
    std::atomic<float>* cachedSamplerSus      = nullptr;
    std::atomic<float>* cachedSamplerRel      = nullptr;
    std::atomic<float>* cachedSamplerCurve    = nullptr;
    std::atomic<float>* cachedSamplerPitchEnvAmt = nullptr;
    std::atomic<float>* cachedSamplerPitchEnvDec = nullptr;
    std::atomic<float>* cachedSamplerLoopOn      = nullptr;
    std::atomic<float>* cachedSamplerLoopStart   = nullptr;
    std::atomic<float>* cachedSamplerLoopEnd     = nullptr;
    std::atomic<float>* cachedSamplerLoopXfade   = nullptr;
    std::atomic<int>    canonicalLoopRefSamples  { 0 };
    mutable std::atomic<bool> cachedHasRootSource       { false };
    mutable std::atomic<bool> cachedHasLayerMatchSource { false };
    void initParamCache();

    // --- サンプラーモード用 (Mono / Poly 12音 + Repitch / Stretch + PicoSampler/Wavetable 準拠デクリック) ---
    static constexpr int kMaxSamplerVoices = 12;

    struct SamplerVoiceSlot
    {
        VoiceState core;
        SamplerAdsr adsr;
        uint64_t ageStamp = 0;
        bool usingStretch = false;
        bool needPreroll = false;
        int activeLatency = 0;
        float currentSemi = 0.0f;

        // PicoSampler / Wavetable 準拠 3.5ms raised-cosine stealTail デクリッカー
        float lastTransL = 0.0f, lastTransR = 0.0f;
        float lastTonalL = 0.0f, lastTonalR = 0.0f;
        float lastLayerL = 0.0f, lastLayerR = 0.0f;
        float lastMixL   = 0.0f, lastMixR   = 0.0f;

        float dcTransL = 0.0f, dcTransR = 0.0f;
        float dcTonalL = 0.0f, dcTonalR = 0.0f;
        float dcLayerL = 0.0f, dcLayerR = 0.0f;
        float dcMixL   = 0.0f, dcMixR   = 0.0f;
        int declickPos = 0;
        int declickLen = 0;

        void captureDeclickTail(double sr) noexcept
        {
            const float peak = std::max({ std::abs(lastTransL), std::abs(lastTransR),
                                          std::abs(lastTonalL), std::abs(lastTonalR),
                                          std::abs(lastLayerL), std::abs(lastLayerR),
                                          std::abs(lastMixL),   std::abs(lastMixR) });
            if (peak > 1.0e-5f)
            {
                dcTransL = lastTransL; dcTransR = lastTransR;
                dcTonalL = lastTonalL; dcTonalR = lastTonalR;
                dcLayerL = lastLayerL; dcLayerR = lastLayerR;
                dcMixL   = lastMixL;   dcMixR   = lastMixR;
                declickLen = std::max(16, static_cast<int>(0.0035 * std::max(1000.0, sr)));
                declickPos = 0;
            }
            else
            {
                declickPos = 0;
                declickLen = 0;
            }
        }

        void clearLastAndTail() noexcept
        {
            lastTransL = lastTransR = lastTonalL = lastTonalR = 0.0f;
            lastLayerL = lastLayerR = lastMixL   = lastMixR   = 0.0f;
            dcTransL = dcTransR = dcTonalL = dcTonalR = 0.0f;
            dcLayerL = dcLayerR = dcMixL   = dcMixR   = 0.0f;
            declickPos = 0;
            declickLen = 0;
        }

        inline float nextDeclickGain() noexcept
        {
            if (declickPos >= declickLen) return 0.0f;
            const float t = 1.0f - static_cast<float>(declickPos) / static_cast<float>(declickLen);
            ++declickPos;
            return 0.5f - 0.5f * std::cos(t * 3.14159265358979323846f);
        }

        bool hasPendingDeclick() const noexcept { return declickPos < declickLen; }
    };

    struct HeldNote { int note = -1; float velocity = 0.0f; };

    struct SamplerStretchImpl;
    std::unique_ptr<SamplerStretchImpl> samplerStretch;
    std::array<SamplerVoiceSlot, kMaxSamplerVoices> samplerVoices;
    std::array<HeldNote, 32> samplerHeldNotes {};
    int samplerHeldCount = 0;
    uint64_t samplerNoteStamp = 0;
    bool wasSamplerModeLastBlock = false;

    juce::AudioBuffer<float> samplerDryBuf;
    juce::AudioBuffer<float> samplerWetBuf;
    juce::AudioBuffer<float> samplerPrerollIn;
    juce::AudioBuffer<float> samplerPrerollOut;
    juce::AudioBuffer<float> samplerStretchMixBuf;

    void resetSamplerVoices(double hostSampleRate) noexcept;
    void initVoiceReadPositions(VoiceState& v, const SharedSampleData* sd) const noexcept;
    void triggerSamplerVoice(int slotIdx, int midiNote, float velocity, const SharedSampleData* sd,
                             bool stretchOn, int rootNote,
                             float atkMs, float decMs, float susLv, float relMs, float curv,
                             bool isBeforeMode) noexcept;
    int selectSamplerVoiceSlot(bool isPoly) const noexcept;

    // --- Signalsmith Stretch 非同期ゼロレイテンシ・ピッチベイクワーカー ---
    struct LanePitchBakeState
    {
        juce::AudioBuffer<float> bakedBuffer;
        uint64_t sourceGen = 0;
        uint64_t bakedSourceGen = 0;
        float bakedSemitones = 0.0f;
        bool valid = false;
    };

    class PitchBakeWorker final : public juce::Thread
    {
    public:
        explicit PitchBakeWorker(AnatomyAudioProcessor& p)
            : juce::Thread("AnatomyPitchBakeWorker"), owner(p) {}
        void run() override { owner.runPitchBakeLoop(*this); }
    private:
        AnatomyAudioProcessor& owner;
    };

    void requestPitchBake(int laneIndex, bool immediate = false) noexcept;
    void invalidateLanePitchBakeLocked(int laneIndex) noexcept;
    void runPitchBakeLoop(juce::Thread& worker);
    void ensureSyncPitchBakeForExport();

    LanePitchBakeState pitchBakeStates[3]; // 0=Transient, 1=Tonal, 2=Layer (lock保護)
    std::atomic<uint32_t> pendingPitchBakeMask{ 0 };
    std::atomic<uint32_t> cancelPitchBakeMask{ 0 };
    std::atomic<juce::int64> pitchBakeRequestTimeMs{ 0 };
    std::atomic<bool> pitchBakeImmediate{ false };
    std::atomic<bool> pitchBakeFinished{ false };
    std::atomic<bool> pitchBakingActive{ false };
    PitchBakeWorker pitchBakeWorker{ *this };

    // --- 複数参照フォルダ管理 & Random 抽選 (全レーン共通ライブラリ + タグ解析) ---
    SampleFolderManager sampleFolderManager;

    // --- ブラウザ専用 RT安全ロックフリー試聴エンジン ---
    AuditionPlayer auditionPlayer;

    // --- ディレクトリ走査キャッシュ (◀▶ サンプル切替高速化) ---
    juce::CriticalSection dirScanLock;
    juce::File lastScannedDir;
    juce::Array<juce::File> cachedFolderFiles;
    juce::int64 lastScanTimeMs = 0;

    // --- UI メーター & プレイヘッド用ロックフリーテレメトリ (DSP 非干渉) ---
    void updateLiveTelemetryRT(const juce::AudioBuffer<float>& outBuf,
                               double fileSr, bool isBefore,
                               float transScale, float tonalScale, float layerScale) noexcept;
    std::atomic<float> meterPeakL{ 0.0f };
    std::atomic<float> meterPeakR{ 0.0f };
    std::atomic<float> livePlayheadMs[4] { { -1.0f }, { -1.0f }, { -1.0f }, { -1.0f } };
    std::atomic<bool>  liveVoiceActive{ false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AnatomyAudioProcessor)
};