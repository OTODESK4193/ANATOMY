#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "DSP/Effects/ADAA_Saturation.h"
#include "DSP/Effects/BitCrusher.h"
#include "DSP/Effects/NoiseGenerator.h"
#include "DSP/Effects/OTT_Multiband.h"
#include "DSP/Effects/GlueCompressor.h"
#include "DSP/Effects/Limiter.h"
#include "DSP/AudioFileLoader.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>
#include <algorithm>
#include <array>

#if defined(_MSC_VER)
 #pragma warning(push)
 #pragma warning(disable: 4244 4267 4305 4458)
#endif
#include "third_party/signalsmith-stretch/signalsmith-stretch.h"
#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

struct AnatomyAudioProcessor::SamplerStretchImpl
{
    std::array<signalsmith::stretch::SignalsmithStretch<float>, AnatomyAudioProcessor::kMaxSamplerVoices> voices;
};

// 型の定義は PluginEditor.h 側で一元管理されているため、再定義（structやenum）は行わない。
// ここでは、オーディオスレッドとUI間で共有される実体（Entity）の定義のみを記述する。
namespace ExportRecordingCore
{
    Lane lanes[4]; // 0: Full, 1: Trans, 2: Tonal, 3: Layer
}

AnatomyAudioProcessor::AnatomyAudioProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
    juce::Thread("AnatomyTimeDomainThread"),
    offlineMixRenderer(*this),
    apvts(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    activeVoice.reset();
    activeIsMuting = false;
    activeMuteGain = 1.0f;

    for (int i = 0; i < maxReleasingVoices; ++i)
    {
        releasingVoices[i].reset();
        releasingIsMuting[i] = false;
        releasingMuteGain[i] = 1.0f;
    }

    auto instantiatePool = [](std::unique_ptr<AudioEffect>* pool, TargetRoute route) {
        pool[0] = std::make_unique<ADAA_Saturation>();
        pool[1] = std::make_unique<BitCrusher>();
        pool[2] = std::make_unique<NoiseGenerator>();
        pool[3] = std::make_unique<OTT_Multiband>();
        pool[4] = std::make_unique<GlueCompressor>();
        pool[5] = std::make_unique<Limiter>();
        pool[6] = std::make_unique<TransientShaper>();
        pool[7] = std::make_unique<AllPassFilter>();
        for (int i = 0; i < kNumEffects; ++i) pool[i]->setTargetRoute(route);
    };

    instantiatePool(transientPool, TargetRoute::Transient);
    instantiatePool(tonalPool, TargetRoute::Tonal);
    instantiatePool(fullMixPool, TargetRoute::FullMix);
    instantiatePool(layerPool, TargetRoute::Layer);

    initParamCache();
    samplerStretch = std::make_unique<SamplerStretchImpl>();

    apvts.addParameterListener("clickLength", this);
    apvts.addParameterListener("clickCurve", this);
    apvts.addParameterListener("sepMode", this);
    apvts.addParameterListener("hybridSplit", this);
    apvts.addParameterListener("hybridFocus", this);
    apvts.addParameterListener("hybridNoise", this);
    apvts.addParameterListener("hybridTight", this);

    juce::StringArray ottParams{ "transOttDepth", "transOttTime", "transOttLowMidXOver", "transOttMidHighXOver", "transOttXoverLink",
                                 "transOtt2On", "transOtt2Depth", "transOtt2Time", "transOtt2LowMidXOver", "transOtt2MidHighXOver",
                                 "tonalOttDepth", "tonalOttTime", "tonalOttLowMidXOver", "tonalOttMidHighXOver", "tonalOttXoverLink",
                                 "tonalOtt2On", "tonalOtt2Depth", "tonalOtt2Time", "tonalOtt2LowMidXOver", "tonalOtt2MidHighXOver",
                                 "fullOttDepth", "fullOttTime", "fullOttLowMidXOver", "fullOttMidHighXOver", "fullOttXoverLink",
                                 "fullOtt2On", "fullOtt2Depth", "fullOtt2Time", "fullOtt2LowMidXOver", "fullOtt2MidHighXOver",
                                 "layerOttDepth", "layerOttTime", "layerOttLowMidXOver", "layerOttMidHighXOver", "layerOttXoverLink",
                                 "layerOtt2On", "layerOtt2Depth", "layerOtt2Time", "layerOtt2LowMidXOver", "layerOtt2MidHighXOver",
                                 "transPitch", "tonalPitch", "layerPitch",
                                 "transPitchMode", "tonalPitchMode", "layerPitchMode",
                                 "transMixGain", "tonalMixGain",
                                 "layerGain", "layerOffset", "tonalDelay" };
    for (const auto& pid : ottParams) apvts.addParameterListener(pid, this);
    for (const juce::String pre : { "trans", "tonal", "full", "layer" })
    {
        for (const char* suf : { "ApFreq", "ApAmount", "ApPinch", "ApMode", "ApGain", "ApClip", "ApMix" })
            apvts.addParameterListener(pre + suf, this);
    }
    for (const juce::String pre : { "trans", "tonal", "layer" })
    {
        apvts.addParameterListener(pre + "Reverse", this);
        for (const char* suf : { "Pan", "Width", "Hpf", "Lpf", "PhaseInv" })
            apvts.addParameterListener(pre + suf, this);
    }
    for (const char* pid : { "tonalDuck", "tonalDuckRel", "layerDuck", "layerDuckRel" })
        apvts.addParameterListener(pid, this);

    synchronizePoolParameters();

    // 既定で FullMix 最終段 (S06) に安全保護 Limiter (Limit / Mix 100% / Ceiling -1.0 dB) を配置
    applyDefaultLimiterOnly();

    pitchBakeWorker.startThread(juce::Thread::Priority::normal);
    offlineMixRenderer.startThread();
    startTimerHz(30);
}

AnatomyAudioProcessor::~AnatomyAudioProcessor()
{
    stopTimer();

    // 1. バックグラウンドスレッドを最優先で安全停止
    pitchBakeWorker.signalThreadShouldExit();
    pitchBakeWorker.notify();
    pitchBakeWorker.stopThread(3000);

    offlineMixRenderer.signalThreadShouldExit();
    offlineMixRenderer.notify();
    offlineMixRenderer.stopThread(3000);

    signalThreadShouldExit();
    stopThread(3000);

    for (int l = 0; l < 4; ++l)
        exportLanes[l].state.store(ExportRecordingCore::State::Idle);

    activeVoice.reset();
    for (int i = 0; i < maxReleasingVoices; ++i)
        releasingVoices[i].reset();

    // 2. パラメータリスナーの解除
    apvts.removeParameterListener("clickLength", this);
    apvts.removeParameterListener("clickCurve", this);
    apvts.removeParameterListener("sepMode", this);
    apvts.removeParameterListener("hybridSplit", this);
    apvts.removeParameterListener("hybridFocus", this);
    apvts.removeParameterListener("hybridNoise", this);
    apvts.removeParameterListener("hybridTight", this);

    juce::StringArray ottParams{ "transOttDepth", "transOttTime", "transOttLowMidXOver", "transOttMidHighXOver", "transOttXoverLink",
                                 "transOtt2On", "transOtt2Depth", "transOtt2Time", "transOtt2LowMidXOver", "transOtt2MidHighXOver",
                                 "tonalOttDepth", "tonalOttTime", "tonalOttLowMidXOver", "tonalOttMidHighXOver", "tonalOttXoverLink",
                                 "tonalOtt2On", "tonalOtt2Depth", "tonalOtt2Time", "tonalOtt2LowMidXOver", "tonalOtt2MidHighXOver",
                                 "fullOttDepth", "fullOttTime", "fullOttLowMidXOver", "fullOttMidHighXOver", "fullOttXoverLink",
                                 "fullOtt2On", "fullOtt2Depth", "fullOtt2Time", "fullOtt2LowMidXOver", "fullOtt2MidHighXOver",
                                 "layerOttDepth", "layerOttTime", "layerOttLowMidXOver", "layerOttMidHighXOver", "layerOttXoverLink",
                                 "layerOtt2On", "layerOtt2Depth", "layerOtt2Time", "layerOtt2LowMidXOver", "layerOtt2MidHighXOver",
                                 "transPitch", "tonalPitch", "layerPitch",
                                 "transPitchMode", "tonalPitchMode", "layerPitchMode",
                                 "transMixGain", "tonalMixGain",
                                 "layerGain", "layerOffset", "tonalDelay" };
    for (const auto& pid : ottParams) apvts.removeParameterListener(pid, this);
    for (const juce::String pre : { "trans", "tonal", "full", "layer" })
    {
        for (const char* suf : { "ApFreq", "ApAmount", "ApPinch", "ApMode", "ApGain", "ApClip", "ApMix" })
            apvts.removeParameterListener(pre + suf, this);
    }
    for (const juce::String pre : { "trans", "tonal", "layer" })
    {
        apvts.removeParameterListener(pre + "Reverse", this);
        for (const char* suf : { "Pan", "Width", "Hpf", "Lpf", "PhaseInv" })
            apvts.removeParameterListener(pre + suf, this);
    }
    for (const char* pid : { "tonalDuck", "tonalDuckRel", "layerDuck", "layerDuckRel" })
        apvts.removeParameterListener(pid, this);

    // 3. メモリ解放
    for (auto* oldData : garbageBin) if (oldData != nullptr) delete oldData;
    garbageBin.clear();

    for (auto* oldFxSnapshot : fxGarbageBin) if (oldFxSnapshot != nullptr) delete oldFxSnapshot;
    fxGarbageBin.clear();

    SharedSampleData* oldData = masterSampleData.exchange(nullptr, std::memory_order_acq_rel);
    if (oldData != nullptr) delete oldData;
}

void AnatomyAudioProcessor::timerCallback()
{
    handleAsyncReanalysis();
    if (pitchBakeFinished.exchange(false, std::memory_order_acq_rel))
    {
        updateActiveSampleData();
        offlineMixRenderer.triggerRender();
    }
    if (pendingReverseRefresh.exchange(false, std::memory_order_acq_rel))
    {
        updateActiveSampleData();
        offlineMixRenderer.triggerRender();
    }
    flushPendingExports();
    auditionPlayer.collectGarbage();
}

juce::AudioProcessorValueTreeState::ParameterLayout AnatomyAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "clickLength", 1 }, "Click Hold (ms)", 0.0f, 50.0f, 10.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "clickCurve", 1 }, "Sustain Fade-In (ms)", 1.0f, 100.0f, 5.0f));

    // V1.3.0: 分離エンジンモード & 4軸ハイブリッドパラメータ / V1.3.11: Sampler モード追加
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "sepMode", 1 }, "Separation Mode",
        juce::StringArray{ "Time", "Hybrid", "Sampler" }, 1));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "samplerMode", 1 }, "Sampler Pitch Mode",
        juce::StringArray{ "Repitch", "Stretch" }, 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{ "samplerPolyMode", 1 }, "Sampler Voicing Mode",
        juce::StringArray{ "Mono", "Poly" }, 1));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{ "samplerRootNote", 1 }, "Sampler Root Note", 24, 96, 60));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerAtk", 1 }, "Sampler Attack (ms)",
        juce::NormalisableRange<float>(0.0f, 2000.0f, 0.1f, 0.30f), 2.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerDec", 1 }, "Sampler Decay (ms)",
        juce::NormalisableRange<float>(1.0f, 5000.0f, 0.1f, 0.30f), 250.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerSus", 1 }, "Sampler Sustain", 0.0f, 1.0f, 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerRel", 1 }, "Sampler Release (ms)",
        juce::NormalisableRange<float>(1.0f, 5000.0f, 0.1f, 0.30f), 180.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerCurve", 1 }, "Sampler ADSR Curve", -1.0f, 1.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "hybridSplit", 1 }, "Hybrid Split (%)", -100.0f, 100.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "hybridFocus", 1 }, "Hybrid Focus (%)", 0.0f, 100.0f, 55.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "hybridNoise", 1 }, "Hybrid Noise Bias (%)", -100.0f, 100.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "hybridTight", 1 }, "Hybrid Tightness (%)", 0.0f, 100.0f, 50.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "transPitch", 1 }, "Transient Pitch (st)", -12.0f, 12.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "tonalPitch", 1 }, "Sustain Pitch (st)", -12.0f, 12.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "layerPitch", 1 }, "Layer Pitch (st)", -12.0f, 12.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ "transPitchMode", 1 }, "Transient Pitch Mode", juce::StringArray{ "Resample", "Stretch" }, 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ "tonalPitchMode", 1 }, "Tonal Pitch Mode", juce::StringArray{ "Resample", "Stretch" }, 1));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ "layerPitchMode", 1 }, "Layer Pitch Mode", juce::StringArray{ "Resample", "Stretch" }, 1));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "sustainRelease", 1 }, "Sustain Release (ms)", 10.0f, 5000.0f, 500.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "transMixGain", 1 }, "Transient Mix Gain (dB)", -60.0f, 6.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "tonalMixGain", 1 }, "Tonal Mix Gain (dB)", -60.0f, 6.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ "layerGain", 1 }, "Layer Mix Gain (dB)", -60.0f, 6.0f, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ "transMute", 1 }, "Transient Mute", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ "tonalMute", 1 }, "Tonal Mute", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ "layerMute", 1 }, "Layer Mute", false));

    // Phase 2: 各ソースレーンの Pan / Width / HPF / LPF / Reverse / Phase Invert (既定値は完全バイパス)
    const juce::StringArray mixPrefixes { "trans", "tonal", "layer" };
    const juce::StringArray mixLabels   { "Transient", "Tonal", "Layer" };
    for (int i = 0; i < 3; ++i)
    {
        const auto& pre = mixPrefixes[i];
        const auto& lbl = mixLabels[i];
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "Pan", 1 }, lbl + " Pan",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "Width", 1 }, lbl + " Width",
            juce::NormalisableRange<float>(0.0f, 2.0f, 0.01f), 1.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "Hpf", 1 }, lbl + " HPF (Hz)",
            juce::NormalisableRange<float>(20.0f, 2000.0f, 0.1f, 0.35f), 20.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "Lpf", 1 }, lbl + " LPF (Hz)",
            juce::NormalisableRange<float>(200.0f, 20000.0f, 0.1f, 0.35f), 20000.0f));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ pre + "Reverse", 1 }, lbl + " Reverse", false));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ pre + "PhaseInv", 1 }, lbl + " Phase Invert", false));
    }

    // Phase 3: Transient トリガー Auto-Duck (個別 Amount & Release ノブ, 既定 0%=完全バイパス)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "tonalDuck", 1 }, "Tonal Duck Amount",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "tonalDuckRel", 1 }, "Tonal Duck Release (ms)",
        juce::NormalisableRange<float>(10.0f, 300.0f, 1.0f, 0.5f), 80.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "layerDuck", 1 }, "Layer Duck Amount",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "layerDuckRel", 1 }, "Layer Duck Release (ms)",
        juce::NormalisableRange<float>(10.0f, 300.0f, 1.0f, 0.5f), 80.0f));

    // Phase 4: Sampler PITCH ENV & CROSSFADE LOOP (既定値は完全バイパス)
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerPitchEnvAmt", 1 }, "Sampler Pitch Env Amount (st)",
        juce::NormalisableRange<float>(-48.0f, 48.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerPitchEnvDec", 1 }, "Sampler Pitch Env Decay (ms)",
        juce::NormalisableRange<float>(1.0f, 1000.0f, 0.1f, 0.4f), 40.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{ "samplerLoopOn", 1 }, "Sampler Loop Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerLoopStart", 1 }, "Sampler Loop Start",
        juce::NormalisableRange<float>(0.0f, 0.998f, 0.0002f), 0.20f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerLoopEnd", 1 }, "Sampler Loop End",
        juce::NormalisableRange<float>(0.002f, 1.0f, 0.0002f), 0.70f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "samplerLoopXfade", 1 }, "Sampler Loop Crossfade",
        juce::NormalisableRange<float>(0.0f, 0.45f, 0.002f), 0.05f));

    // Tonal の再生開始位置を前後にずらす（負=前、正=後ろ）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "tonalDelay", 1 }, "Tonal Offset (ms)",
        juce::NormalisableRange<float>(-500.0f, 500.0f, 0.1f, 0.5f, true),
        0.0f));

    // Layer の再生開始位置オフセット（0〜500ms）
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ "layerOffset", 1 }, "Layer Offset (ms)",
        juce::NormalisableRange<float>(0.0f, 500.0f, 0.1f, 0.5f),
        0.0f));

    juce::StringArray prefixes{ "trans", "tonal", "full", "layer" };
    for (const auto& pre : prefixes)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "SatDrive", 1 }, pre + " Saturation Drive", 1.0f, 16.0f, 2.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "SatMix", 1 }, pre + " Saturation Mix", 0.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ pre + "SatType", 1 }, pre + " Saturation Type",
            juce::StringArray{ "Soft Tanh", "Hard Clip", "Triode", "Tape", "Transformer", "JFET", "BJT", "Wavefold", "Exciter", "Cubic" }, 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "SatTrim", 1 }, pre + " Saturation Output Trim (dB)", -12.0f, 12.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "SatPre", 1 }, pre + " Saturation Pre HPF (Hz)", 20.0f, 2000.0f, 20.0f));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "BcBits", 1 }, pre + " Bitcrusher Bits", 2.0f, 24.0f, 8.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "BcDown", 1 }, pre + " Bitcrusher Downsample", 1.0f, 32.0f, 4.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "BcMix", 1 }, pre + " Bitcrusher Mix", 0.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "BcJitter", 1 }, pre + " Bitcrusher Jitter", 0.0f, 1.0f, 0.0f));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsDecay", 1 }, pre + " Noise Decay (ms)", 1.0f, 1000.0f, 100.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsMix", 1 }, pre + " Noise Mix", 0.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsType", 1 }, pre + " Noise Type", 0.0f, 3.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsGain", 1 }, pre + " Noise Gain (dB)", -60.0f, 0.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsAttack", 1 }, pre + " Noise Attack (ms)", 0.0f, 50.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "NsBpFreq", 1 }, pre + " Noise BP Freq (Hz)", 0.0f, 4000.0f, 0.0f));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "OttDepth", 1 }, pre + " OTT Depth", 0.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "OttTime", 1 }, pre + " OTT Time Multiplier", 0.1f, 10.0f, 1.35f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "OttLowMidXOver", 1 }, pre + " OTT Low/Mid X-Over", 40.0f, 1000.0f, 140.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "OttMidHighXOver", 1 }, pre + " OTT Mid/High X-Over", 1000.0f, 15000.0f, 3800.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "OttGateFloor", 1 }, pre + " OTT Gate Floor (dBFS)", -70.0f, -20.0f, -45.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ pre + "OttPhaseMode", 1 }, pre + " OTT Phase Mode", juce::StringArray{ "Color", "Align" }, 1));
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ pre + "OttXoverLink", 1 }, pre + " OTT X-Over Link", true));

        // OTT Stage 2 (OTTx2 Dual Cascade)
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ pre + "Ott2On", 1 }, pre + " OTT2 Enable", true));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2Depth", 1 }, pre + " OTT2 Depth", 0.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2Time", 1 }, pre + " OTT2 Time Multiplier", 0.1f, 10.0f, 1.35f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2LowMidXOver", 1 }, pre + " OTT2 Low/Mid X-Over", 40.0f, 1000.0f, 140.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2MidHighXOver", 1 }, pre + " OTT2 Mid/High X-Over", 1000.0f, 15000.0f, 3800.0f));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueDepth", 1 }, pre + " Glue Mix",              0.0f,   1.0f,    0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueThr",   1 }, pre + " Glue Threshold (dBFS)", -40.0f, 0.0f,  -18.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueRatio", 1 }, pre + " Glue Ratio",              1.0f, 20.0f,    2.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueAtk",   1 }, pre + " Glue Attack (ms)",         1.0f, 100.0f,  30.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueRel",   1 }, pre + " Glue Release (ms)",        10.0f, 1000.0f, 200.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "GlueMkp",   1 }, pre + " Glue Makeup (dB)",        -12.0f,  12.0f,   0.0f));

        juce::StringArray bands{ "Low", "Mid", "High" };
        for (const auto& b : bands)
        {
            float defUp = (b == "Low") ? 0.60f : ((b == "Mid") ? 0.40f : 0.15f);
            float defDown = (b == "Low") ? 0.75f : ((b == "Mid") ? 0.70f : 0.60f);

            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott" + b + "Up", 1 }, pre + " OTT " + b + " Upward Comp", 0.0f, 100.0f, defUp * 100.0f));
            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott" + b + "Down", 1 }, pre + " OTT " + b + " Downward Comp", 0.0f, 100.0f, defDown * 100.0f));
            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott" + b + "Gain", 1 }, pre + " OTT " + b + " Band Gain", -24.0f, 24.0f, 0.0f));

            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2" + b + "Up", 1 }, pre + " OTT2 " + b + " Upward Comp", 0.0f, 100.0f, defUp * 100.0f));
            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2" + b + "Down", 1 }, pre + " OTT2 " + b + " Downward Comp", 0.0f, 100.0f, defDown * 100.0f));
            params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "Ott2" + b + "Gain", 1 }, pre + " OTT2 " + b + " Band Gain", -24.0f, 24.0f, 0.0f));
        }

        const bool isFull = (pre == "full");
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "LimGain", 1 }, pre + " Limiter In Gain (dB)", 0.0f, 24.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "LimCeil", 1 }, pre + " Limiter Ceiling (dB)", -24.0f, 0.0f, isFull ? -1.0f : -0.1f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "LimMix", 1 }, pre + " Limiter Mix", 0.0f, 1.0f, isFull ? 1.0f : 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{ pre + "LimMode", 1 }, pre + " Limiter Mode", juce::StringArray{ "Limit", "Clip" }, 0));

        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "TsAttack",  1 }, pre + " Transient Attack",  -1.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "TsSustain", 1 }, pre + " Transient Sustain", -1.0f, 1.0f, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{ pre + "TsMix",     1 }, pre + " Transient Shaper Mix", 0.0f, 1.0f, 0.0f));

        // AP_Filter (Kilohearts Disperser 型 ×1/×2/×4 最大128段オールパスフィルター)
        auto apFreqRange  = juce::NormalisableRange<float>(20.0f, 20000.0f, 0.1f, 0.25f);
        auto apPinchRange = juce::NormalisableRange<float>(0.5f, 10.0f, 0.001f, 0.30f);
        auto apGainRange  = juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f);
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "ApFreq", 1 }, pre + " AP_Filter Frequency",
            apFreqRange, 200.0f, juce::AudioParameterFloatAttributes().withLabel("Hz")));
        params.push_back(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{ pre + "ApAmount", 1 }, pre + " AP_Filter Amount", 0, 32, 8));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "ApPinch", 1 }, pre + " AP_Filter Pinch", apPinchRange, 0.707f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ pre + "ApMode", 1 }, pre + " AP_Filter Mode", juce::StringArray{ "x1", "x2", "x4" }, 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "ApGain", 1 }, pre + " AP_Filter Out Gain",
            apGainRange, 0.0f, juce::AudioParameterFloatAttributes().withLabel("dB")));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{ pre + "ApClip", 1 }, pre + " AP_Filter Safety Clip", true));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ pre + "ApMix", 1 }, pre + " AP_Filter Mix", 0.0f, 1.0f, 1.0f));
    }

    return { params.begin(), params.end() };
}

void AnatomyAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    separator.prepare(sampleRate);
    auditionPlayer.prepare(sampleRate);

    float rampSamples = static_cast<float> (std::max(1.0, 0.0015 * sampleRate));
    releaseFactor = std::exp(std::log(0.001f) / rampSamples);

    activeVoice.reallocateShifters(sampleRate);
    for (int i = 0; i < maxReleasingVoices; ++i) releasingVoices[i].reallocateShifters(sampleRate);

    const int safetyBufferSize = std::max(8192, samplesPerBlock * 2);
    transientBlockBuffer.setSize(2, safetyBufferSize, false, false, true);
    tonalBlockBuffer.setSize(2, safetyBufferSize, false, false, true);
    layerBlockBuffer.setSize(2, safetyBufferSize, false, false, true);

    const int exportBufferSize = static_cast<int>(std::max(1.0, 6.0 * sampleRate));
    for (int l = 0; l < 4; ++l)
    {
        exportLanes[l].buffer.setSize(2, exportBufferSize, false, false, true);
        exportLanes[l].buffer.clear();
    }

    for (int i = 0; i < kNumEffects; ++i)
    {
        transientPool[i]->prepare(sampleRate, safetyBufferSize);
        tonalPool[i]->prepare(sampleRate, safetyBufferSize);
        fullMixPool[i]->prepare(sampleRate, safetyBufferSize);
        layerPool[i]->prepare(sampleRate, safetyBufferSize);
    }

    transientChain.prepare(sampleRate, safetyBufferSize);
    tonalChain.prepare(sampleRate, safetyBufferSize);
    fullMixChain.prepare(sampleRate, safetyBufferSize);
    layerChain.prepare(sampleRate, safetyBufferSize);

    // SmoothedValue: ~5ms のランプタイムでジッパーノイズを排除
    smoothedTransGain.reset(sampleRate, 0.005);
    smoothedTonalGain.reset(sampleRate, 0.005);
    smoothedLayerGain.reset(sampleRate, 0.005);

    for (int i = 0; i < 3; ++i)
        laneMixProcessors[i].prepare(sampleRate, safetyBufferSize);
    autoDuckFollower.prepare(sampleRate);

    // サンプラーモード (Mono / Poly 12音 + Stretch + ADSR) の RT 安全事前確保
    samplerDryBuf.setSize(2, safetyBufferSize, false, false, true);
    samplerWetBuf.setSize(2, safetyBufferSize, false, false, true);
    samplerStretchMixBuf.setSize(2, safetyBufferSize, false, false, true);
    samplerPrerollIn.setSize(2, 1024, false, false, true);
    samplerPrerollOut.setSize(2, 1024, false, false, true);
    resetSamplerVoices(sampleRate);

    if (!pitchBakeWorker.isThreadRunning())
        pitchBakeWorker.startThread(juce::Thread::Priority::normal);
    if (!offlineMixRenderer.isThreadRunning())
        offlineMixRenderer.startThread();
}

void AnatomyAudioProcessor::resetSamplerVoices(double hostSampleRate) noexcept
{
    const double sr = (hostSampleRate > 0.0) ? hostSampleRate : 44100.0;
    const int blockSmp = juce::jlimit(1024, 8192, static_cast<int>(std::round(sr * 0.064)));
    const int intervalSmp = std::max(256, blockSmp / 4);

    samplerHeldCount = 0;
    samplerNoteStamp = 0;
    for (int i = 0; i < kMaxSamplerVoices; ++i)
    {
        auto& v = samplerVoices[static_cast<size_t>(i)];
        v.core.reset();
        v.adsr.prepare(sr);
        v.ageStamp = 0;
        v.usingStretch = false;
        v.needPreroll = false;
        v.activeLatency = 0;
        v.currentSemi = 0.0f;
        v.clearLastAndTail();
        if (samplerStretch != nullptr)
        {
            samplerStretch->voices[static_cast<size_t>(i)].configure(2, blockSmp, intervalSmp, false);
            samplerStretch->voices[static_cast<size_t>(i)].reset();
        }
    }
}

void AnatomyAudioProcessor::initVoiceReadPositions(VoiceState& v, const SharedSampleData* sd) const noexcept
{
    const double fSr = (sd != nullptr && sd->getSampleRate() > 0.0) ? sd->getSampleRate() : fileSampleRate;
    const float fmStartMs = fullMixStartOffsetMs.load(std::memory_order_relaxed);
    const float fmEndMs   = fullMixEndOffsetMs.load(std::memory_order_relaxed);
    const double fullStartSmp = (fmEndMs > 0.0f && fmStartMs > 0.0f && fSr > 0.0)
                              ? ((static_cast<double>(fmStartMs) / 1000.0) * fSr)
                              : 0.0;

    v.clickReadIndex = fullStartSmp;
    const float tonalDelayMs = apvts.getRawParameterValue("tonalDelay")->load(std::memory_order_relaxed);
    v.sustainReadIndex = fullStartSmp - (static_cast<double>(tonalDelayMs) / 1000.0) * fSr;
    const float layerOffsetMs = apvts.getRawParameterValue("layerOffset")->load(std::memory_order_relaxed);
    v.layerReadIndex = fullStartSmp - (static_cast<double>(layerOffsetMs) / 1000.0) * fSr;
    v.elapsedSamples = 0.0;
}

int AnatomyAudioProcessor::selectSamplerVoiceSlot(bool isPoly) const noexcept
{
    if (!isPoly)
        return 0;

    // 1. 完全に空き（デクリックテールも終了）のボイス
    for (int i = 0; i < kMaxSamplerVoices; ++i)
    {
        const auto& v = samplerVoices[static_cast<size_t>(i)];
        if (!v.core.isActive && !v.hasPendingDeclick())
            return i;
    }

    // 2. ボイス本体は停止済みだが短いデクリックテールのみ残っているボイス
    for (int i = 0; i < kMaxSamplerVoices; ++i)
    {
        if (!samplerVoices[static_cast<size_t>(i)].core.isActive)
            return i;
    }

    // 3. Wavetable 準拠: リリース中ボイスの中で最も音量が小さい（同値なら古い）ボイスを優先奪取
    int stealIdx = -1;
    float lowestEnv = 2.0f;
    uint64_t oldestRelStamp = std::numeric_limits<uint64_t>::max();
    for (int i = 0; i < kMaxSamplerVoices; ++i)
    {
        const auto& v = samplerVoices[static_cast<size_t>(i)];
        if (v.core.isActive && v.adsr.isReleasing())
        {
            const float lv = v.adsr.getLevel();
            if (lv < lowestEnv - 1.0e-4f || (std::abs(lv - lowestEnv) <= 1.0e-4f && v.ageStamp < oldestRelStamp))
            {
                lowestEnv = lv;
                oldestRelStamp = v.ageStamp;
                stealIdx = i;
            }
        }
    }
    if (stealIdx >= 0) return stealIdx;

    // 4. 最も古い保持中ボイス
    uint64_t oldestStamp = std::numeric_limits<uint64_t>::max();
    stealIdx = 0;
    for (int i = 0; i < kMaxSamplerVoices; ++i)
    {
        const auto& v = samplerVoices[static_cast<size_t>(i)];
        if (v.ageStamp < oldestStamp)
        {
            oldestStamp = v.ageStamp;
            stealIdx = i;
        }
    }
    return stealIdx;
}

void AnatomyAudioProcessor::triggerSamplerVoice(int slotIdx, int midiNote, float velocity, const SharedSampleData* sd,
                                                  bool stretchOn, int rootNote,
                                                  float atkMs, float decMs, float susLv, float relMs, float curv,
                                                  bool isBeforeMode) noexcept
{
    if (sd == nullptr || slotIdx < 0 || slotIdx >= kMaxSamplerVoices) return;

    auto& v = samplerVoices[static_cast<size_t>(slotIdx)];
    // PicoSampler / Wavetable 準拠: 発音中ボイスを再トリガー／奪取する直前に出力振幅を 3.5ms raised-cosine テールへ退避
    if (v.core.isActive)
        v.captureDeclickTail(currentSampleRate);
    v.lastTransL = v.lastTransR = v.lastTonalL = v.lastTonalR = 0.0f;
    v.lastLayerL = v.lastLayerR = v.lastMixL   = v.lastMixR   = 0.0f;

    v.core.sampleData = sd;
    initVoiceReadPositions(v.core, sd);
    v.core.triggerVelocity = velocity;
    v.core.isActive = true;
    v.core.isReleasing = false;
    v.core.releaseGain = 1.0f;
    v.core.currentMidiNote = midiNote;
    v.core.resetProcessing();
    v.ageStamp = ++samplerNoteStamp;

    const double baseRate = (sd->getSampleRate() > 0.0 && currentSampleRate > 0.0)
        ? (sd->getSampleRate() / currentSampleRate) : 1.0;
    const float semi = static_cast<float>(midiNote - rootNote);
    v.currentSemi = semi;

    if (!stretchOn)
    {
        v.core.pitchRatio = baseRate * std::pow(2.0, static_cast<double>(semi) / 12.0);
        v.usingStretch = false;
        v.needPreroll = false;
        v.activeLatency = 0;
    }
    else
    {
        v.core.pitchRatio = baseRate;
        v.usingStretch = (std::abs(semi) >= 0.01f) && (samplerStretch != nullptr) && !isBeforeMode;
        if (v.usingStretch)
        {
            auto& st = samplerStretch->voices[static_cast<size_t>(slotIdx)];
            st.reset();
            const float limit = juce::jlimit(0.0f, 0.45f, 10000.0f / static_cast<float>(std::max(1.0, currentSampleRate)));
            st.setTransposeSemitones(semi, limit);
            v.activeLatency = std::max(0, st.inputLatency() + st.outputLatency());
            v.needPreroll = true;
        }
        else
        {
            v.needPreroll = false;
            v.activeLatency = 0;
        }
    }

    v.adsr.noteOn(atkMs, decMs, susLv, relMs, curv);
}

void AnatomyAudioProcessor::releaseResources()
{
    auditionPlayer.stop();
    samplerHeldCount = 0;
    for (auto& v : samplerVoices)
    {
        v.core.reset();
        v.adsr.reset();
        v.usingStretch = false;
        v.needPreroll = false;
        v.activeLatency = 0;
        v.clearLastAndTail();
    }
    activeVoice.reset();
    for (int i = 0; i < maxReleasingVoices; ++i)
        releasingVoices[i].reset();

    for (int l = 0; l < 4; ++l)
        exportLanes[l].state.store(ExportRecordingCore::State::Idle);
}

bool AnatomyAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::mono()
        || layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void AnatomyAudioProcessor::initParamCache()
{
    // エフェクト型ポインタとAPVTSパラメータポインタを一括キャッシュ。
    // コンストラクタで1回だけ呼ばれ、processBlock毎のdynamic_cast/ハッシュ検索を完全排除。
    std::unique_ptr<AudioEffect>* pools[4] = { transientPool, tonalPool, fullMixPool, layerPool };
    const juce::String prefixes[4] = { "trans", "tonal", "full", "layer" };
    const juce::String bandNames[3] = { "Low", "Mid", "High" };

    for (int i = 0; i < 4; ++i)
    {
        auto& c = cachedLanes[i];
        const auto& pre = prefixes[i];
        auto* pool = pools[i];

        c.sat  = static_cast<ADAA_Saturation*>(pool[0].get());
        c.bc   = static_cast<BitCrusher*>(pool[1].get());
        c.ns   = static_cast<NoiseGenerator*>(pool[2].get());
        c.ott  = static_cast<OTT_Multiband*>(pool[3].get());
        c.glue = static_cast<GlueCompressor*>(pool[4].get());
        c.lim  = static_cast<Limiter*>(pool[5].get());
        c.ts   = static_cast<TransientShaper*>(pool[6].get());
        c.apf  = static_cast<AllPassFilter*>(pool[7].get());

        c.satDrive = apvts.getRawParameterValue(pre + "SatDrive");
        c.satMix   = apvts.getRawParameterValue(pre + "SatMix");
        c.satType  = apvts.getRawParameterValue(pre + "SatType");
        c.satTrim  = apvts.getRawParameterValue(pre + "SatTrim");
        c.satPre   = apvts.getRawParameterValue(pre + "SatPre");

        c.bcBits   = apvts.getRawParameterValue(pre + "BcBits");
        c.bcDown   = apvts.getRawParameterValue(pre + "BcDown");
        c.bcMix    = apvts.getRawParameterValue(pre + "BcMix");
        c.bcJitter = apvts.getRawParameterValue(pre + "BcJitter");

        c.nsDecay  = apvts.getRawParameterValue(pre + "NsDecay");
        c.nsMix    = apvts.getRawParameterValue(pre + "NsMix");
        c.nsType   = apvts.getRawParameterValue(pre + "NsType");
        c.nsGain   = apvts.getRawParameterValue(pre + "NsGain");
        c.nsAttack = apvts.getRawParameterValue(pre + "NsAttack");
        c.nsBpFreq = apvts.getRawParameterValue(pre + "NsBpFreq");

        c.ottDepth      = apvts.getRawParameterValue(pre + "OttDepth");
        c.ottTime       = apvts.getRawParameterValue(pre + "OttTime");
        c.ottLowMidXOver = apvts.getRawParameterValue(pre + "OttLowMidXOver");
        c.ottMidHighXOver = apvts.getRawParameterValue(pre + "OttMidHighXOver");
        c.ottGateFloor  = apvts.getRawParameterValue(pre + "OttGateFloor");
        c.ottPhaseMode  = apvts.getRawParameterValue(pre + "OttPhaseMode");
        c.ottXoverLink  = apvts.getRawParameterValue(pre + "OttXoverLink");
        for (int b = 0; b < 3; ++b)
        {
            c.ottBandUp[b]   = apvts.getRawParameterValue(pre + "Ott" + bandNames[b] + "Up");
            c.ottBandDown[b] = apvts.getRawParameterValue(pre + "Ott" + bandNames[b] + "Down");
            c.ottBandGain[b] = apvts.getRawParameterValue(pre + "Ott" + bandNames[b] + "Gain");
        }

        c.ott2On           = apvts.getRawParameterValue(pre + "Ott2On");
        c.ott2Depth        = apvts.getRawParameterValue(pre + "Ott2Depth");
        c.ott2Time         = apvts.getRawParameterValue(pre + "Ott2Time");
        c.ott2LowMidXOver  = apvts.getRawParameterValue(pre + "Ott2LowMidXOver");
        c.ott2MidHighXOver = apvts.getRawParameterValue(pre + "Ott2MidHighXOver");
        for (int b = 0; b < 3; ++b)
        {
            c.ott2BandUp[b]   = apvts.getRawParameterValue(pre + "Ott2" + bandNames[b] + "Up");
            c.ott2BandDown[b] = apvts.getRawParameterValue(pre + "Ott2" + bandNames[b] + "Down");
            c.ott2BandGain[b] = apvts.getRawParameterValue(pre + "Ott2" + bandNames[b] + "Gain");
        }

        c.glueDepth = apvts.getRawParameterValue(pre + "GlueDepth");
        c.glueThr   = apvts.getRawParameterValue(pre + "GlueThr");
        c.glueRatio = apvts.getRawParameterValue(pre + "GlueRatio");
        c.glueAtk   = apvts.getRawParameterValue(pre + "GlueAtk");
        c.glueRel   = apvts.getRawParameterValue(pre + "GlueRel");
        c.glueMkp   = apvts.getRawParameterValue(pre + "GlueMkp");

        c.limGain = apvts.getRawParameterValue(pre + "LimGain");
        c.limCeil = apvts.getRawParameterValue(pre + "LimCeil");
        c.limMix  = apvts.getRawParameterValue(pre + "LimMix");
        c.limMode = apvts.getRawParameterValue(pre + "LimMode");

        c.tsAttack  = apvts.getRawParameterValue(pre + "TsAttack");
        c.tsSustain = apvts.getRawParameterValue(pre + "TsSustain");
        c.tsMix     = apvts.getRawParameterValue(pre + "TsMix");

        c.apFreq    = apvts.getRawParameterValue(pre + "ApFreq");
        c.apAmount  = apvts.getRawParameterValue(pre + "ApAmount");
        c.apPinch   = apvts.getRawParameterValue(pre + "ApPinch");
        c.apMode    = apvts.getRawParameterValue(pre + "ApMode");
        c.apGain    = apvts.getRawParameterValue(pre + "ApGain");
        c.apClip    = apvts.getRawParameterValue(pre + "ApClip");
        c.apMix     = apvts.getRawParameterValue(pre + "ApMix");
    }

    cachedSepMode     = apvts.getRawParameterValue("sepMode");
    cachedHybridSplit = apvts.getRawParameterValue("hybridSplit");
    cachedHybridFocus = apvts.getRawParameterValue("hybridFocus");
    cachedHybridNoise = apvts.getRawParameterValue("hybridNoise");
    cachedHybridTight = apvts.getRawParameterValue("hybridTight");
    cachedTransPitchMode = apvts.getRawParameterValue("transPitchMode");
    cachedTonalPitchMode = apvts.getRawParameterValue("tonalPitchMode");
    cachedLayerPitchMode = apvts.getRawParameterValue("layerPitchMode");
    cachedTransMute      = apvts.getRawParameterValue("transMute");
    cachedTonalMute      = apvts.getRawParameterValue("tonalMute");
    cachedLayerMute      = apvts.getRawParameterValue("layerMute");
    const juce::String mixPre[3] = { "trans", "tonal", "layer" };
    for (int i = 0; i < 3; ++i)
    {
        cachedMix[i].pan      = apvts.getRawParameterValue(mixPre[i] + "Pan");
        cachedMix[i].width    = apvts.getRawParameterValue(mixPre[i] + "Width");
        cachedMix[i].hpf      = apvts.getRawParameterValue(mixPre[i] + "Hpf");
        cachedMix[i].lpf      = apvts.getRawParameterValue(mixPre[i] + "Lpf");
        cachedMix[i].reverse  = apvts.getRawParameterValue(mixPre[i] + "Reverse");
        cachedMix[i].phaseInv = apvts.getRawParameterValue(mixPre[i] + "PhaseInv");
    }
    cachedTonalDuck    = apvts.getRawParameterValue("tonalDuck");
    cachedTonalDuckRel = apvts.getRawParameterValue("tonalDuckRel");
    cachedLayerDuck    = apvts.getRawParameterValue("layerDuck");
    cachedLayerDuckRel = apvts.getRawParameterValue("layerDuckRel");
    cachedSamplerMode     = apvts.getRawParameterValue("samplerMode");
    cachedSamplerPolyMode = apvts.getRawParameterValue("samplerPolyMode");
    cachedSamplerRootNote = apvts.getRawParameterValue("samplerRootNote");
    cachedSamplerAtk      = apvts.getRawParameterValue("samplerAtk");
    cachedSamplerDec      = apvts.getRawParameterValue("samplerDec");
    cachedSamplerSus      = apvts.getRawParameterValue("samplerSus");
    cachedSamplerRel      = apvts.getRawParameterValue("samplerRel");
    cachedSamplerCurve    = apvts.getRawParameterValue("samplerCurve");
    cachedSamplerPitchEnvAmt = apvts.getRawParameterValue("samplerPitchEnvAmt");
    cachedSamplerPitchEnvDec = apvts.getRawParameterValue("samplerPitchEnvDec");
    cachedSamplerLoopOn      = apvts.getRawParameterValue("samplerLoopOn");
    cachedSamplerLoopStart   = apvts.getRawParameterValue("samplerLoopStart");
    cachedSamplerLoopEnd     = apvts.getRawParameterValue("samplerLoopEnd");
    cachedSamplerLoopXfade   = apvts.getRawParameterValue("samplerLoopXfade");
}

SeparationParams AnatomyAudioProcessor::buildCurrentSeparationParams() const noexcept
{
    SeparationParams p;
    p.mode = getSeparationMode();
    if (p.mode == SeparationMode::Sampler)
        p.mode = (lastSeparatedMode == SeparationMode::TimeDomain) ? SeparationMode::TimeDomain : SeparationMode::Hybrid4D;
    if (auto* v = apvts.getRawParameterValue("clickLength")) p.clickHoldMs   = v->load(std::memory_order_relaxed);
    if (auto* v = apvts.getRawParameterValue("clickCurve"))  p.sustainFadeMs = v->load(std::memory_order_relaxed);
    if (cachedHybridSplit != nullptr) p.splitBalance   = cachedHybridSplit->load(std::memory_order_relaxed) * 0.01f;
    if (cachedHybridFocus != nullptr) p.focusSharpness = cachedHybridFocus->load(std::memory_order_relaxed) * 0.01f;
    if (cachedHybridNoise != nullptr) p.noiseBias      = cachedHybridNoise->load(std::memory_order_relaxed) * 0.01f;
    if (cachedHybridTight != nullptr) p.tightness      = cachedHybridTight->load(std::memory_order_relaxed) * 0.01f;
    return p;
}

void AnatomyAudioProcessor::synchronizePoolParameters() noexcept
{
    // キャッシュ済みポインタからの直接ロード。dynamic_cast・ハッシュ検索ゼロ。
    for (int i = 0; i < 4; ++i)
    {
        const auto& c = cachedLanes[i];

        if (c.sat && c.satDrive)
        {
            c.sat->setDrive(c.satDrive->load());
            if (c.satMix) c.sat->setMix(c.satMix->load());
            if (c.satType) c.sat->setType(static_cast<int>(c.satType->load()));
            if (c.satTrim) c.sat->setOutputTrimDb(c.satTrim->load());
            if (c.satPre) c.sat->setPreCutoffHz(c.satPre->load());
        }

        if (c.bc && c.bcBits)
        {
            c.bc->setBits(c.bcBits->load());
            if (c.bcDown) c.bc->setDownsample(c.bcDown->load());
            if (c.bcMix) c.bc->setMix(c.bcMix->load());
            if (c.bcJitter) c.bc->setJitter(c.bcJitter->load());
        }

        if (c.ns && c.nsDecay)
        {
            c.ns->setDecay(c.nsDecay->load());
            if (c.nsMix) c.ns->setMix(c.nsMix->load());
            if (c.nsType) c.ns->setNoiseType(static_cast<int>(c.nsType->load()));
            if (c.nsGain) c.ns->setGainDb(c.nsGain->load());
            if (c.nsAttack) c.ns->setAttack(c.nsAttack->load());
            if (c.nsBpFreq) c.ns->setBpCenterHz(c.nsBpFreq->load());
        }

        if (c.ott && c.ottDepth)
        {
            c.ott->setMix(c.ottDepth->load());
            if (c.ottTime) c.ott->setTimeMultiplier(c.ottTime->load());
            if (c.ottLowMidXOver) c.ott->setLowMidXOver(c.ottLowMidXOver->load());
            if (c.ottMidHighXOver) c.ott->setMidHighXOver(c.ottMidHighXOver->load());
            if (c.ottGateFloor) c.ott->setGateFloorDb(c.ottGateFloor->load());
            if (c.ottPhaseMode) c.ott->setPhaseMode(static_cast<int>(c.ottPhaseMode->load()));
            if (c.ottXoverLink) c.ott->setXoverLink(c.ottXoverLink->load() >= 0.5f);
            for (int b = 0; b < 3; ++b)
            {
                if (c.ottBandUp[b]) c.ott->setBandUpward(b, c.ottBandUp[b]->load());
                if (c.ottBandDown[b]) c.ott->setBandDownward(b, c.ottBandDown[b]->load());
                if (c.ottBandGain[b]) c.ott->setBandGainDb(b, c.ottBandGain[b]->load());
            }

            // OTT Stage 2 (OTTx2 Dual Cascade)
            if (c.ott2On) c.ott->setStage2On(c.ott2On->load() >= 0.5f);
            if (c.ott2Depth) c.ott->setStage2Mix(c.ott2Depth->load());
            if (c.ott2Time) c.ott->setStage2TimeMultiplier(c.ott2Time->load());
            if (c.ott2LowMidXOver) c.ott->setStage2LowMidXOver(c.ott2LowMidXOver->load());
            if (c.ott2MidHighXOver) c.ott->setStage2MidHighXOver(c.ott2MidHighXOver->load());
            for (int b = 0; b < 3; ++b)
            {
                if (c.ott2BandUp[b]) c.ott->setStage2BandUpward(b, c.ott2BandUp[b]->load());
                if (c.ott2BandDown[b]) c.ott->setStage2BandDownward(b, c.ott2BandDown[b]->load());
                if (c.ott2BandGain[b]) c.ott->setStage2BandGainDb(b, c.ott2BandGain[b]->load());
            }
        }

        if (c.glue && c.glueDepth)
        {
            c.glue->setMix(c.glueDepth->load());
            if (c.glueThr) c.glue->setThresholdDb(c.glueThr->load());
            if (c.glueRatio) c.glue->setRatio(c.glueRatio->load());
            if (c.glueAtk) c.glue->setAttackMs(c.glueAtk->load());
            if (c.glueRel) c.glue->setReleaseMs(c.glueRel->load());
            if (c.glueMkp) c.glue->setMakeupDb(c.glueMkp->load());
        }

        if (c.lim && c.limCeil)
        {
            if (c.limGain) c.lim->setInputGain(c.limGain->load());
            c.lim->setCeiling(c.limCeil->load());
            if (c.limMix) c.lim->setMix(c.limMix->load());
            if (c.limMode) c.lim->setMode(static_cast<int>(c.limMode->load()));
        }

        if (c.ts && c.tsMix)
        {
            if (c.tsAttack) c.ts->setAttack(c.tsAttack->load());
            if (c.tsSustain) c.ts->setSustain(c.tsSustain->load());
            c.ts->setMix(c.tsMix->load());
        }

        if (c.apf && c.apFreq)
        {
            c.apf->setFrequency(c.apFreq->load());
            if (c.apAmount) c.apf->setAmount(static_cast<int>(std::round(c.apAmount->load())));
            if (c.apPinch)  c.apf->setPinch(c.apPinch->load());
            if (c.apMode)   c.apf->setCascadeMode(static_cast<int>(std::round(c.apMode->load())));
            if (c.apGain)   c.apf->setOutputGainDb(c.apGain->load());
            if (c.apClip)   c.apf->setSafetyClip(c.apClip->load() >= 0.5f);
            if (c.apMix)    c.apf->setMix(c.apMix->load());
        }
    }
}

void AnatomyAudioProcessor::updateRouteOrder(TargetRoute route, const std::vector<int>& activeEffectIndices)
{
    // エフェクト処理順を保持（エディタ再構築時の復元用）
    if (route == TargetRoute::Transient)     transEffectOrder = activeEffectIndices;
    else if (route == TargetRoute::Tonal)    tonalEffectOrder = activeEffectIndices;
    else if (route == TargetRoute::FullMix)  fullMixEffectOrder = activeEffectIndices;
    else if (route == TargetRoute::Layer)    layerEffectOrder = activeEffectIndices;

    std::vector<AudioEffect*> sortedFX;
    sortedFX.reserve(activeEffectIndices.size());
    for (const int idx : activeEffectIndices)
    {
        if (idx < 0 || idx >= kNumEffects) continue;
        if (route == TargetRoute::Transient)     sortedFX.push_back(transientPool[idx].get());
        else if (route == TargetRoute::Tonal)    sortedFX.push_back(tonalPool[idx].get());
        else if (route == TargetRoute::FullMix)  sortedFX.push_back(fullMixPool[idx].get());
        else if (route == TargetRoute::Layer)    sortedFX.push_back(layerPool[idx].get());
    }
    if (route == TargetRoute::Transient)     transientChain.updateChain(sortedFX, fxGarbageBin);
    else if (route == TargetRoute::Tonal)    tonalChain.updateChain(sortedFX, fxGarbageBin);
    else if (route == TargetRoute::FullMix)  fullMixChain.updateChain(sortedFX, fxGarbageBin);
    else if (route == TargetRoute::Layer)    layerChain.updateChain(sortedFX, fxGarbageBin);

    offlineMixRenderer.triggerRender();
}

void AnatomyAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    // Ableton Live 対策: prepareToPlay より先に新サンプルレートで呼ばれた場合のフェイルセーフ
    const double hostSr = getSampleRate();
    if (hostSr > 0.0 && std::abs(hostSr - currentSampleRate) > 1.0)
    {
        buffer.clear();
        return;
    }

    // INIT ボタンによる全レーンクリア要求: RT 安全に発音中ボイスを即リセット
    if (pendingClearVoices.exchange(false, std::memory_order_acq_rel))
    {
        activeVoice.reset();
        activeIsMuting = false;
        activeMuteGain = 1.0f;
        samplerHeldCount = 0;
        for (auto& v : samplerVoices)
        {
            v.core.reset();
            v.adsr.reset();
            v.usingStretch = false;
            v.needPreroll = false;
            v.activeLatency = 0;
            v.clearLastAndTail();
        }
        for (int i = 0; i < maxReleasingVoices; ++i)
        {
            releasingVoices[i].reset();
            releasingIsMuting[i] = false;
            releasingMuteGain[i] = 1.0f;
        }
        for (int l = 0; l < 4; ++l)
            exportLanes[l].state.store(ExportRecordingCore::State::Idle, std::memory_order_release);
    }

    float* outL = buffer.getWritePointer(0);
    float* outR = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    bool isBeforeMode = beforeAfterBypasser.julesIsBeforeBypassed();

    if (transientBlockBuffer.getNumSamples() < numSamples || transientBlockBuffer.getNumChannels() < numChannels)
    {
        buffer.clear();
        return;
    }

    for (int l = 0; l < 4; ++l)
    {
        if (exportLanes[l].state.load(std::memory_order_acquire) == ExportRecordingCore::State::Request)
        {
            exportLanes[l].buffer.clear();
            exportLanes[l].writePos = 0;
            exportLanes[l].sampleCounter = 0;
            exportLanes[l].noteOffSample = static_cast<int>(0.4 * currentSampleRate);
            exportLanes[l].isNoteOffTriggered = false;
            exportLanes[l].state.store(ExportRecordingCore::State::Recording, std::memory_order_release);

            for (int i = 0; i < 4; ++i)
                if (cachedLanes[i].ns != nullptr) cachedLanes[i].ns->trigger();

            if (activeVoice.isActive) activeVoice.resetProcessing();
            SharedSampleData* currentDataSnapshot = masterSampleData.load(std::memory_order_acquire);
            if (currentDataSnapshot != nullptr)
            {
                activeVoice.sampleData = currentDataSnapshot;
                initVoiceReadPositions(activeVoice, currentDataSnapshot);
                activeVoice.triggerVelocity = 1.0f;
                activeVoice.isActive = true;
                activeVoice.isReleasing = false;
                activeVoice.releaseGain = 1.0f;
                activeVoice.currentMidiNote = 60;
                activeVoice.pitchRatio = (activeVoice.sampleData->getSampleRate() > 0.0 && currentSampleRate > 0.0)
                    ? (activeVoice.sampleData->getSampleRate() / currentSampleRate) : 1.0;
                activeIsMuting = false;
                activeMuteGain = 1.0f;
                activeVoice.resetProcessing();
                customTransientReplacer.reset();
                customTonalReplacer.reset();
                customLayerReplacer.reset();
            }
        }
    }

    synchronizePoolParameters();
    transientBlockBuffer.clear();
    tonalBlockBuffer.clear();
    layerBlockBuffer.clear();

    SharedSampleData* currentDataSnapshot = masterSampleData.load(std::memory_order_acquire);

    const bool isSamplerMode = (getSeparationMode() == SeparationMode::Sampler);
    const bool samplerStretchOn = isSamplerMode && (cachedSamplerMode != nullptr)
                               && (cachedSamplerMode->load(std::memory_order_relaxed) >= 0.5f);
    const bool samplerIsPoly = isSamplerMode && ((cachedSamplerPolyMode == nullptr)
                               || (cachedSamplerPolyMode->load(std::memory_order_relaxed) >= 0.5f));
    const int samplerRootNote = (cachedSamplerRootNote != nullptr)
                              ? juce::jlimit(24, 96, juce::roundToInt(cachedSamplerRootNote->load(std::memory_order_relaxed)))
                              : 60;
    const float samplerAtkMs = cachedSamplerAtk ? cachedSamplerAtk->load(std::memory_order_relaxed) : 2.0f;
    const float samplerDecMs = cachedSamplerDec ? cachedSamplerDec->load(std::memory_order_relaxed) : 250.0f;
    const float samplerSusLv = cachedSamplerSus ? cachedSamplerSus->load(std::memory_order_relaxed) : 1.0f;
    const float samplerRelMs = cachedSamplerRel ? cachedSamplerRel->load(std::memory_order_relaxed) : 180.0f;
    const float samplerCurv  = cachedSamplerCurve ? cachedSamplerCurve->load(std::memory_order_relaxed) : 0.0f;

    if (isSamplerMode != wasSamplerModeLastBlock)
    {
        wasSamplerModeLastBlock = isSamplerMode;
        activeVoice.reset();
        activeIsMuting = false;
        activeMuteGain = 1.0f;
        for (int i = 0; i < maxReleasingVoices; ++i)
        {
            releasingVoices[i].reset();
            releasingIsMuting[i] = false;
            releasingMuteGain[i] = 1.0f;
        }
        samplerHeldCount = 0;
        for (auto& v : samplerVoices)
        {
            if (v.core.isActive) v.captureDeclickTail(currentSampleRate);
            v.core.reset();
            v.adsr.reset();
            v.usingStretch = false;
            v.needPreroll = false;
            v.activeLatency = 0;
        }
    }

    float clickHold = apvts.getRawParameterValue("clickLength")->load();
    float clickCurve = apvts.getRawParameterValue("clickCurve")->load();
    float transPitchVal = apvts.getRawParameterValue("transPitch")->load();
    float tonalPitchVal = apvts.getRawParameterValue("tonalPitch")->load();
    float layerPitchVal = apvts.getRawParameterValue("layerPitch")->load();
    float relMs = apvts.getRawParameterValue("sustainRelease")->load();

    float transScale = std::pow(2.0f, transPitchVal / 12.0f);
    float tonalScale = std::pow(2.0f, tonalPitchVal / 12.0f);
    float layerScale = std::pow(2.0f, layerPitchVal / 12.0f);

    float* transL = transientBlockBuffer.getWritePointer(0);
    float* transR = numChannels > 1 ? transientBlockBuffer.getWritePointer(1) : nullptr;
    float* tonalL = tonalBlockBuffer.getWritePointer(0);
    float* tonalR = numChannels > 1 ? tonalBlockBuffer.getWritePointer(1) : nullptr;
    float* layerL = layerBlockBuffer.getWritePointer(0);
    float* layerR = numChannels > 1 ? layerBlockBuffer.getWritePointer(1) : nullptr;

    // ------------------------------------------------------------------
    // SAMPLER モード (Mono / Poly 12音 + Repitch / Stretch + 3.5ms raised-cosine stealTail)
    // ------------------------------------------------------------------
    if (isSamplerMode)
    {
        SamplerModParams sMod;
        sMod.pitchEnvAmtSt  = getSamplerPitchEnvAmt();
        sMod.pitchEnvDecMs  = getSamplerPitchEnvDec();
        sMod.loopOn         = isSamplerLoopEnabled();
        sMod.loopStartRatio = getSamplerLoopStart();
        sMod.loopEndRatio   = getSamplerLoopEnd();
        sMod.loopXfadeRatio = getSamplerLoopXfade();
        const SamplerModParams* sModPtr = (std::abs(sMod.pitchEnvAmtSt) >= 0.01f || sMod.loopOn) ? &sMod : nullptr;

        for (auto& v : samplerVoices)
            v.adsr.updateParams(samplerAtkMs, samplerDecMs, samplerSusLv, samplerRelMs, samplerCurv);

        for (const auto metadata : midiMessages)
        {
            const auto msg = metadata.getMessage();
            if (msg.isNoteOn())
            {
                const int note = msg.getNoteNumber();
                const float vel = msg.getFloatVelocity();

                for (int i = 0; i < 4; ++i)
                    if (cachedLanes[i].ns != nullptr) cachedLanes[i].ns->trigger();

                // heldNotes スタック更新 (重複除去して末尾へ追加)
                for (int i = 0; i < samplerHeldCount; ++i)
                {
                    if (samplerHeldNotes[static_cast<size_t>(i)].note == note)
                    {
                        for (int j = i; j < samplerHeldCount - 1; ++j)
                            samplerHeldNotes[static_cast<size_t>(j)] = samplerHeldNotes[static_cast<size_t>(j + 1)];
                        --samplerHeldCount;
                        break;
                    }
                }
                if (samplerHeldCount < static_cast<int>(samplerHeldNotes.size()))
                    samplerHeldNotes[static_cast<size_t>(samplerHeldCount++)] = { note, vel };

                if (currentDataSnapshot != nullptr)
                {
                    // Poly 時は同一ノートが鳴っていたらリリースへ移行し位相二重化を防止 (Wavetable 準拠)
                    if (samplerIsPoly)
                    {
                        for (auto& v : samplerVoices)
                            if (v.core.isActive && v.core.currentMidiNote == note)
                                v.adsr.noteOff();
                    }

                    const int slotIdx = selectSamplerVoiceSlot(samplerIsPoly);
                    triggerSamplerVoice(slotIdx, note, vel, currentDataSnapshot,
                                        samplerStretchOn, samplerRootNote,
                                        samplerAtkMs, samplerDecMs, samplerSusLv, samplerRelMs, samplerCurv,
                                        isBeforeMode);
                    customTransientReplacer.reset();
                    customTonalReplacer.reset();
                    customLayerReplacer.reset();
                }
            }
            else if (msg.isNoteOff())
            {
                const int note = msg.getNoteNumber();
                for (int i = 0; i < samplerHeldCount; ++i)
                {
                    if (samplerHeldNotes[static_cast<size_t>(i)].note == note)
                    {
                        for (int j = i; j < samplerHeldCount - 1; ++j)
                            samplerHeldNotes[static_cast<size_t>(j)] = samplerHeldNotes[static_cast<size_t>(j + 1)];
                        --samplerHeldCount;
                        break;
                    }
                }

                if (!samplerIsPoly && samplerHeldCount > 0 && currentDataSnapshot != nullptr)
                {
                    // Mono 時: まだ他の鍵が押されていれば直近の押下音へ滑らかに復帰 (PicoSampler 準拠)
                    auto& v0 = samplerVoices[0];
                    if (v0.core.isActive && v0.core.currentMidiNote == note)
                    {
                        const auto& prev = samplerHeldNotes[static_cast<size_t>(samplerHeldCount - 1)];
                        triggerSamplerVoice(0, prev.note, prev.velocity, currentDataSnapshot,
                                            samplerStretchOn, samplerRootNote,
                                            samplerAtkMs, samplerDecMs, samplerSusLv, samplerRelMs, samplerCurv,
                                            isBeforeMode);
                    }
                }
                else
                {
                    for (auto& v : samplerVoices)
                        if (v.core.isActive && v.core.currentMidiNote == note)
                            v.adsr.noteOff();
                }
            }
            else if (msg.isAllNotesOff())
            {
                samplerHeldCount = 0;
                for (auto& v : samplerVoices)
                    if (v.core.isActive)
                        v.adsr.noteOff();
            }
        }

        const int soloNow = currentSoloMode.load(std::memory_order_relaxed);
        const bool playTrans = (soloNow == 0) ? !isLaneMuted(1) : (soloNow == 1);
        const bool playTonal = (soloNow == 0) ? !isLaneMuted(2) : (soloNow == 2);
        const bool playLayer = (soloNow == 0) ? !isLaneMuted(3) : (soloNow == 3);
        const float tgMix = playTrans ? std::pow(10.0f, apvts.getRawParameterValue("transMixGain")->load() / 20.0f) : 0.0f;
        const float ngMix = playTonal ? std::pow(10.0f, apvts.getRawParameterValue("tonalMixGain")->load() / 20.0f) : 0.0f;
        const float lgMix = playLayer ? std::pow(10.0f, apvts.getRawParameterValue("layerGain")->load() / 20.0f) : 0.0f;

        samplerStretchMixBuf.clear(0, numSamples);
        float* smL = samplerStretchMixBuf.getWritePointer(0);
        float* smR = samplerStretchMixBuf.getWritePointer(1);

        const int maxVoices = samplerIsPoly ? kMaxSamplerVoices : 1;
        for (int vi = 0; vi < maxVoices; ++vi)
        {
            auto& v = samplerVoices[static_cast<size_t>(vi)];
            if (!v.core.isActive && !v.hasPendingDeclick())
                continue;

            // 先に別モードから残ったデクリックテールがあればすべて吐き出す (モード切替時も無クリック)
            if (!v.core.isActive)
            {
                for (int s = 0; s < numSamples && v.hasPendingDeclick(); ++s)
                {
                    const float dw = v.nextDeclickGain();
                    transL[s] += v.dcTransL * dw; if (transR) transR[s] += v.dcTransR * dw;
                    tonalL[s] += v.dcTonalL * dw; if (tonalR) tonalR[s] += v.dcTonalR * dw;
                    layerL[s] += v.dcLayerL * dw; if (layerR) layerR[s] += v.dcLayerR * dw;
                    smL[s]    += v.dcMixL   * dw; smR[s]                += v.dcMixR   * dw;
                }
                continue;
            }

            if (v.usingStretch && samplerStretch != nullptr)
            {
                auto& st = samplerStretch->voices[static_cast<size_t>(vi)];
                if (v.needPreroll)
                {
                    v.needPreroll = false;
                    int remaining = std::min(v.activeLatency, 16384);
                    const int maxChunk = samplerPrerollIn.getNumSamples();
                    while (remaining > 0)
                    {
                        const int chunk = std::min(remaining, maxChunk);
                        float* pInL = samplerPrerollIn.getWritePointer(0);
                        float* pInR = samplerPrerollIn.getWritePointer(1);
                        for (int k = 0; k < chunk; ++k)
                        {
                            float vtL = 0.0f, vtR = 0.0f, voL = 0.0f, voR = 0.0f, vlL = 0.0f, vlR = 0.0f;
                            generateVoiceSample(v.core, vtL, vtR, voL, voR, vlL, vlR, clickHold, clickCurve, transScale, tonalScale, currentSampleRate, -1, sModPtr);
                            pInL[k] = vtL * tgMix + voL * ngMix + vlL * lgMix;
                            pInR[k] = vtR * tgMix + voR * ngMix + vlR * lgMix;
                        }
                        const float* inPtrs[2] = { samplerPrerollIn.getReadPointer(0), samplerPrerollIn.getReadPointer(1) };
                        float* outPtrs[2] = { samplerPrerollOut.getWritePointer(0), samplerPrerollOut.getWritePointer(1) };
                        st.process(inPtrs, chunk, outPtrs, chunk);
                        remaining -= chunk;
                    }
                }

                const int maxDry = std::min(numSamples, samplerDryBuf.getNumSamples());
                float* dL = samplerDryBuf.getWritePointer(0);
                float* dR = samplerDryBuf.getWritePointer(1);
                for (int s = 0; s < maxDry; ++s)
                {
                    float vtL = 0.0f, vtR = 0.0f, voL = 0.0f, voR = 0.0f, vlL = 0.0f, vlR = 0.0f;
                    generateVoiceSample(v.core, vtL, vtR, voL, voR, vlL, vlR, clickHold, clickCurve, transScale, tonalScale, currentSampleRate, -1, sModPtr);
                    dL[s] = vtL * tgMix + voL * ngMix + vlL * lgMix;
                    dR[s] = vtR * tgMix + voR * ngMix + vlR * lgMix;
                }

                int pos = 0;
                constexpr int kStretchChunk = 512;
                while (pos < maxDry)
                {
                    const int len = std::min(kStretchChunk, maxDry - pos);
                    const float* inPtrs[2] = { samplerDryBuf.getReadPointer(0) + pos, samplerDryBuf.getReadPointer(1) + pos };
                    float* outPtrs[2] = { samplerWetBuf.getWritePointer(0) + pos, samplerWetBuf.getWritePointer(1) + pos };
                    st.process(inPtrs, len, outPtrs, len);
                    pos += len;
                }

                const float* wL = samplerWetBuf.getReadPointer(0);
                const float* wR = samplerWetBuf.getReadPointer(1);
                for (int s = 0; s < maxDry; ++s)
                {
                    const float env = v.adsr.processNextSample();
                    const float cL = wL[s] * env;
                    const float cR = wR[s] * env;
                    const float dw = v.nextDeclickGain();
                    smL[s] += cL + v.dcMixL * dw;
                    smR[s] += cR + v.dcMixR * dw;
                    transL[s] += v.dcTransL * dw; if (transR) transR[s] += v.dcTransR * dw;
                    tonalL[s] += v.dcTonalL * dw; if (tonalR) tonalR[s] += v.dcTonalR * dw;
                    layerL[s] += v.dcLayerL * dw; if (layerR) layerR[s] += v.dcLayerR * dw;
                    v.lastMixL = cL; v.lastMixR = cR;
                }
            }
            else
            {
                for (int s = 0; s < numSamples; ++s)
                {
                    float vtL = 0.0f, vtR = 0.0f, voL = 0.0f, voR = 0.0f, vlL = 0.0f, vlR = 0.0f;
                    generateVoiceSample(v.core, vtL, vtR, voL, voR, vlL, vlR, clickHold, clickCurve, transScale, tonalScale, currentSampleRate, -1, sModPtr);
                    const float env = v.adsr.processNextSample();
                    const float cTransL = vtL * env, cTransR = vtR * env;
                    const float cTonalL = voL * env, cTonalR = voR * env;
                    const float cLayerL = vlL * env, cLayerR = vlR * env;
                    const float dw = v.nextDeclickGain();

                    transL[s] += cTransL + v.dcTransL * dw;
                    if (transR) transR[s] += cTransR + v.dcTransR * dw;
                    tonalL[s] += cTonalL + v.dcTonalL * dw;
                    if (tonalR) tonalR[s] += cTonalR + v.dcTonalR * dw;
                    layerL[s] += cLayerL + v.dcLayerL * dw;
                    if (layerR) layerR[s] += cLayerR + v.dcLayerR * dw;
                    smL[s] += v.dcMixL * dw;
                    smR[s] += v.dcMixR * dw;

                    v.lastTransL = cTransL; v.lastTransR = cTransR;
                    v.lastTonalL = cTonalL; v.lastTonalR = cTonalR;
                    v.lastLayerL = cLayerL; v.lastLayerR = cLayerR;
                }
            }

            if (!v.adsr.isActive())
            {
                v.core.reset();
                v.usingStretch = false;
                v.activeLatency = 0;
            }
        }

        if (isBeforeMode)
        {
            for (int sample = 0; sample < numSamples; ++sample)
            {
                outL[sample] = transL[sample] + tonalL[sample] + smL[sample];
                if (outR != nullptr && transR != nullptr && tonalR != nullptr)
                    outR[sample] = transR[sample] + tonalR[sample] + smR[sample];
            }
            auditionPlayer.processAndMix(buffer);
            updateLiveTelemetryRT(buffer, fileSampleRate, true, transScale, tonalScale, layerScale);
            return;
        }

        transientChain.process(transientBlockBuffer);
        tonalChain.process(tonalBlockBuffer);
        layerChain.process(layerBlockBuffer);

        laneMixProcessors[0].processInPlace(transientBlockBuffer, getLaneMixParams(1));
        laneMixProcessors[1].processInPlace(tonalBlockBuffer,     getLaneMixParams(2));
        laneMixProcessors[2].processInPlace(layerBlockBuffer,     getLaneMixParams(3));
        autoDuckFollower.applySidechain(transientBlockBuffer, tonalBlockBuffer, layerBlockBuffer,
            getTonalDuck(), getTonalDuckRelMs(), getLayerDuck(), getLayerDuckRelMs());

        smoothedTransGain.setTargetValue(tgMix);
        smoothedTonalGain.setTargetValue(ngMix);
        smoothedLayerGain.setTargetValue(lgMix);
        for (int sample = 0; sample < numSamples; ++sample)
        {
            const float tg = smoothedTransGain.getNextValue();
            const float ng = smoothedTonalGain.getNextValue();
            const float lg = smoothedLayerGain.getNextValue();
            outL[sample] = (transL[sample] * tg) + (tonalL[sample] * ng) + (layerL[sample] * lg) + smL[sample];
            if (outR != nullptr && transR != nullptr && tonalR != nullptr && layerR != nullptr)
                outR[sample] = (transR[sample] * tg) + (tonalR[sample] * ng) + (layerR[sample] * lg) + smR[sample];
        }

        fullMixChain.process(buffer);
        auditionPlayer.processAndMix(buffer);
        updateLiveTelemetryRT(buffer, fileSampleRate, false, transScale, tonalScale, layerScale);
        return;
    }

    // ------------------------------------------------------------------
    // 従来 TIME / HYBRID 4D モード (既存動作を 100% 保持)
    // ------------------------------------------------------------------
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isNoteOn())
        {
            for (int i = 0; i < 4; ++i)
                if (cachedLanes[i].ns != nullptr) cachedLanes[i].ns->trigger();

            if (activeVoice.isActive)
            {
                int slotToUse = 0;
                for (int i = 0; i < maxReleasingVoices; ++i) { if (!releasingVoices[i].isActive) { slotToUse = i; break; } }
                releasingVoices[slotToUse].sampleData = activeVoice.sampleData;
                releasingVoices[slotToUse].clickReadIndex = activeVoice.clickReadIndex;
                releasingVoices[slotToUse].sustainReadIndex = activeVoice.sustainReadIndex;
                releasingVoices[slotToUse].layerReadIndex = activeVoice.layerReadIndex;
                releasingVoices[slotToUse].elapsedSamples = activeVoice.elapsedSamples;
                releasingVoices[slotToUse].pitchRatio = activeVoice.pitchRatio;
                releasingVoices[slotToUse].triggerVelocity = activeVoice.triggerVelocity;
                releasingVoices[slotToUse].releaseGain = activeVoice.releaseGain;
                releasingVoices[slotToUse].currentMidiNote = activeVoice.currentMidiNote;
                releasingVoices[slotToUse].isActive = true;
                releasingVoices[slotToUse].isReleasing = true;
                releasingIsMuting[slotToUse] = true;
                releasingMuteGain[slotToUse] = activeMuteGain;
                std::swap(releasingVoices[slotToUse].transShifter, activeVoice.transShifter);
                std::swap(releasingVoices[slotToUse].tonalShifter, activeVoice.tonalShifter);
                activeVoice.resetProcessing();
            }

            if (currentDataSnapshot != nullptr)
            {
                activeVoice.sampleData = currentDataSnapshot;
                initVoiceReadPositions(activeVoice, currentDataSnapshot);

                activeVoice.triggerVelocity = msg.getFloatVelocity();
                activeVoice.isActive = true;
                activeVoice.isReleasing = false;
                activeVoice.releaseGain = 1.0f;
                activeVoice.currentMidiNote = msg.getNoteNumber();
                activeVoice.pitchRatio = (activeVoice.sampleData->getSampleRate() > 0.0 && currentSampleRate > 0.0)
                    ? (activeVoice.sampleData->getSampleRate() / currentSampleRate) : 1.0;

                activeIsMuting = false;
                activeMuteGain = 1.0f;
                activeVoice.resetProcessing();
                customTransientReplacer.reset();
                customTonalReplacer.reset();
                customLayerReplacer.reset();
            }
        }
        else if (msg.isNoteOff())
        {
            if (activeVoice.isActive && activeVoice.currentMidiNote == msg.getNoteNumber())
                activeVoice.isReleasing = true;
        }
    }

    float rampSamples = static_cast<float> ((relMs / 1000.0f) * currentSampleRate);
    float dynamicReleaseFactor = std::exp(std::log(0.001f) / std::max(1.0f, rampSamples));
    float muteFactor = std::exp(std::log(0.001f) / std::max(1.0f, static_cast<float>(0.0015 * currentSampleRate)));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (int l = 0; l < 4; ++l)
        {
            if (exportLanes[l].state.load() == ExportRecordingCore::State::Recording)
            {
                if (!exportLanes[l].isNoteOffTriggered &&
                    exportLanes[l].sampleCounter == exportLanes[l].noteOffSample)
                {
                    if (activeVoice.isActive && activeVoice.currentMidiNote == 60)
                    {
                        activeVoice.isReleasing = true;
                    }
                    exportLanes[l].isNoteOffTriggered = true;
                }
                exportLanes[l].sampleCounter++;
            }
        }

        float mixedTransL = 0.0f, mixedTransR = 0.0f;
        float mixedTonalL = 0.0f, mixedTonalR = 0.0f;
        float mixedLayerL = 0.0f, mixedLayerR = 0.0f;

        float transEndSamples = (transEndOffsetMs / 1000.0f) * static_cast<float>(fileSampleRate);
        float tonalEndSamples = (tonalEndOffsetMs / 1000.0f) * static_cast<float>(fileSampleRate);
        // 分離エンジンのcos²フェード区間（clickCurve ms）を含める。
        // holdだけでゲートすると、フェード区間のトランジェント成分が消失し
        // trans+tonal ≠ original になる。
        float transHoldSamples = ((clickHold + clickCurve) / 1000.0f) * static_cast<float>(fileSampleRate);

        if (activeVoice.isActive)
        {
            float vTransL = 0.0f, vTransR = 0.0f; float vTonalL = 0.0f, vTonalR = 0.0f;
            float vLayerL = 0.0f, vLayerR = 0.0f;
            generateVoiceSample(activeVoice, vTransL, vTransR, vTonalL, vTonalR, vLayerL, vLayerR, clickHold, clickCurve, transScale, tonalScale, currentSampleRate);

            if (!isSamplerMode && activeVoice.isReleasing) activeVoice.releaseGain *= dynamicReleaseFactor;
            if (activeIsMuting) activeMuteGain *= muteFactor;

            if (!isBeforeMode)
            {
                const auto* sd = activeVoice.sampleData;
                const bool useTimeGate = (sd == nullptr) || (sd->getSeparationMode() == SeparationMode::TimeDomain);
                const bool hasCustomTrans = (sd != nullptr) && sd->isCustomTrans();
                const float effTransScale = (sd != nullptr && sd->isTransPitchBaked()) ? 1.0f : transScale;
                const float effTonalScale = (sd != nullptr && sd->isTonalPitchBaked()) ? 1.0f : tonalScale;
                const float effLayerScale = (sd != nullptr && sd->isLayerPitchBaked()) ? 1.0f : layerScale;

                const double effClickPos = ((transStartOffsetMs / 1000.0f) * fileSampleRate)
                                         + (activeVoice.clickReadIndex * static_cast<double>(effTransScale));
                const double effSustainPos = ((tonalStartOffsetMs / 1000.0f) * fileSampleRate)
                                           + ((activeVoice.sustainReadIndex >= 0.0)
                                               ? (activeVoice.sustainReadIndex * static_cast<double>(effTonalScale))
                                               : activeVoice.sustainReadIndex);
                const int layerBufLen = (sd != nullptr) ? sd->getLayerBuffer().getNumSamples() : 0;
                const double effLayerPos = ((layerStartOffsetMs / 1000.0f) * fileSampleRate)
                                         + ((activeVoice.layerReadIndex >= 0.0)
                                             ? (activeVoice.layerReadIndex * static_cast<double>(effLayerScale))
                                             : activeVoice.layerReadIndex);
                const float layerEndSamples = (layerEndOffsetMs > 0.0f)
                    ? ((layerEndOffsetMs / 1000.0f) * static_cast<float>(fileSampleRate))
                    : static_cast<float>(layerBufLen);

                const bool tonalDone = (tonalEndSamples <= 0.0f) || (effSustainPos >= tonalEndSamples);
                const bool layerDone = (layerBufLen == 0) || (effLayerPos >= layerEndSamples);
                const bool transDone = (transEndSamples <= 0.0f)
                                     || ((useTimeGate && !hasCustomTrans)
                                         ? ((activeVoice.clickReadIndex * static_cast<double>(effTransScale)) >= std::min(transHoldSamples, transEndSamples))
                                         : (effClickPos >= transEndSamples));

                if ((tonalDone && layerDone && transDone) || activeVoice.releaseGain <= 0.001f || activeMuteGain <= 0.001f)
                {
                    activeVoice.reset(); activeIsMuting = false; activeMuteGain = 1.0f;
                }
            }
            else
            {
                const auto* sd = activeVoice.sampleData;
                int soloMode = currentSoloMode.load(std::memory_order_acquire);
                if (soloMode == 0)
                {
                    const int rawLen = (sd != nullptr) ? sd->getRawInputBuffer().getNumSamples() : 0;
                    if (activeVoice.clickReadIndex >= rawLen)
                    {
                        activeVoice.reset(); activeIsMuting = false; activeMuteGain = 1.0f;
                    }
                }
                else
                {
                    double clickPos = ((transStartOffsetMs / 1000.0f) * fileSampleRate) + activeVoice.clickReadIndex;
                    double sustainPos = ((tonalStartOffsetMs / 1000.0f) * fileSampleRate) + activeVoice.sustainReadIndex;
                    double layerPos = ((layerStartOffsetMs / 1000.0f) * fileSampleRate) + activeVoice.layerReadIndex;
                    double checkIdx = (soloMode == 1) ? clickPos : ((soloMode == 2) ? sustainPos : layerPos);
                    int bufLen = 0;
                    if (sd != nullptr)
                        bufLen = (soloMode == 1) ? sd->getOrigTransBuffer().getNumSamples()
                               : ((soloMode == 2) ? sd->getOrigTonalBuffer().getNumSamples()
                                                  : sd->getLayerBuffer().getNumSamples());
                    if (checkIdx >= bufLen || activeVoice.releaseGain <= 0.001f || activeMuteGain <= 0.001f)
                    {
                        activeVoice.reset(); activeIsMuting = false; activeMuteGain = 1.0f;
                    }
                }
            }

            mixedTransL += vTransL * activeMuteGain; mixedTransR += vTransR * activeMuteGain;
            mixedTonalL += vTonalL * activeMuteGain; mixedTonalR += vTonalR * activeMuteGain;
            mixedLayerL += vLayerL * activeMuteGain; mixedLayerR += vLayerR * activeMuteGain;
        }

        for (int i = 0; i < maxReleasingVoices; ++i)
        {
            if (releasingVoices[i].isActive)
            {
                float vTransL = 0.0f, vTransR = 0.0f; float vTonalL = 0.0f, vTonalR = 0.0f;
                float vLayerL = 0.0f, vLayerR = 0.0f;
                generateVoiceSample(releasingVoices[i], vTransL, vTransR, vTonalL, vTonalR, vLayerL, vLayerR, clickHold, clickCurve, transScale, tonalScale, currentSampleRate);

                if (releasingVoices[i].isReleasing) releasingVoices[i].releaseGain *= dynamicReleaseFactor;
                if (releasingIsMuting[i]) releasingMuteGain[i] *= muteFactor;

                if (!isBeforeMode)
                {
                    const auto* sd = releasingVoices[i].sampleData;
                    const bool useTimeGate = (sd == nullptr) || (sd->getSeparationMode() == SeparationMode::TimeDomain);
                    const bool hasCustomTrans = (sd != nullptr) && sd->isCustomTrans();
                    const float effTransScale = (sd != nullptr && sd->isTransPitchBaked()) ? 1.0f : transScale;
                    const float effTonalScale = (sd != nullptr && sd->isTonalPitchBaked()) ? 1.0f : tonalScale;
                    const float effLayerScale = (sd != nullptr && sd->isLayerPitchBaked()) ? 1.0f : layerScale;

                    const double effClickPos = ((transStartOffsetMs / 1000.0f) * fileSampleRate)
                                             + (releasingVoices[i].clickReadIndex * static_cast<double>(effTransScale));
                    const double effSustainPos = ((tonalStartOffsetMs / 1000.0f) * fileSampleRate)
                                               + ((releasingVoices[i].sustainReadIndex >= 0.0)
                                                   ? (releasingVoices[i].sustainReadIndex * static_cast<double>(effTonalScale))
                                                   : releasingVoices[i].sustainReadIndex);
                    const int layerBufLen = (sd != nullptr) ? sd->getLayerBuffer().getNumSamples() : 0;
                    const double effLayerPos = ((layerStartOffsetMs / 1000.0f) * fileSampleRate)
                                             + ((releasingVoices[i].layerReadIndex >= 0.0)
                                                 ? (releasingVoices[i].layerReadIndex * static_cast<double>(effLayerScale))
                                                 : releasingVoices[i].layerReadIndex);
                    const float layerEndSamples = (layerEndOffsetMs > 0.0f)
                        ? ((layerEndOffsetMs / 1000.0f) * static_cast<float>(fileSampleRate))
                        : static_cast<float>(layerBufLen);

                    const bool tonalDone = (tonalEndSamples <= 0.0f) || (effSustainPos >= tonalEndSamples);
                    const bool layerDone = (layerBufLen == 0) || (effLayerPos >= layerEndSamples);
                    const bool transDone = (transEndSamples <= 0.0f)
                                         || ((useTimeGate && !hasCustomTrans)
                                             ? ((releasingVoices[i].clickReadIndex * static_cast<double>(effTransScale)) >= std::min(transHoldSamples, transEndSamples))
                                             : (effClickPos >= transEndSamples));

                    if ((tonalDone && layerDone && transDone) || releasingVoices[i].releaseGain <= 0.001f || releasingMuteGain[i] <= 0.001f)
                    {
                        releasingVoices[i].reset(); releasingIsMuting[i] = false; releasingMuteGain[i] = 1.0f;
                    }
                }
                else
                {
                    const auto* sd = releasingVoices[i].sampleData;
                    int soloMode = currentSoloMode.load(std::memory_order_acquire);
                    if (soloMode == 0)
                    {
                        const int rawLen = (sd != nullptr) ? sd->getRawInputBuffer().getNumSamples() : 0;
                        if (releasingVoices[i].clickReadIndex >= rawLen)
                        {
                            releasingVoices[i].reset(); releasingIsMuting[i] = false; releasingMuteGain[i] = 1.0f;
                        }
                    }
                    else
                    {
                        double clickPos = ((transStartOffsetMs / 1000.0f) * fileSampleRate) + releasingVoices[i].clickReadIndex;
                        double sustainPos = ((tonalStartOffsetMs / 1000.0f) * fileSampleRate) + releasingVoices[i].sustainReadIndex;
                        double layerPos = ((layerStartOffsetMs / 1000.0f) * fileSampleRate) + releasingVoices[i].layerReadIndex;
                        double checkIdx = (soloMode == 1) ? clickPos : ((soloMode == 2) ? sustainPos : layerPos);
                        int bufLen = 0;
                        if (sd != nullptr)
                            bufLen = (soloMode == 1) ? sd->getOrigTransBuffer().getNumSamples()
                                   : ((soloMode == 2) ? sd->getOrigTonalBuffer().getNumSamples()
                                                      : sd->getLayerBuffer().getNumSamples());
                        if (checkIdx >= bufLen || releasingVoices[i].releaseGain <= 0.001f || releasingMuteGain[i] <= 0.001f)
                        {
                            releasingVoices[i].reset(); releasingIsMuting[i] = false; releasingMuteGain[i] = 1.0f;
                        }
                    }
                }

                mixedTransL += vTransL * releasingMuteGain[i]; mixedTransR += vTransR * releasingMuteGain[i];
                mixedTonalL += vTonalL * releasingMuteGain[i]; mixedTonalR += vTonalR * releasingMuteGain[i];
                mixedLayerL += vLayerL * releasingMuteGain[i]; mixedLayerR += vLayerR * releasingMuteGain[i];
            }
        }

        transL[sample] = mixedTransL; if (transR != nullptr) transR[sample] = mixedTransR;
        tonalL[sample] = mixedTonalL; if (tonalR != nullptr) tonalR[sample] = mixedTonalR;
        layerL[sample] = mixedLayerL; if (layerR != nullptr) layerR[sample] = mixedLayerR;
    }

    if (isBeforeMode)
    {
        for (int sample = 0; sample < numSamples; ++sample)
        {
            outL[sample] = transL[sample] + tonalL[sample];
            if (outR != nullptr && transR != nullptr && tonalR != nullptr)
                outR[sample] = transR[sample] + tonalR[sample];
        }
        auditionPlayer.processAndMix(buffer);
        updateLiveTelemetryRT(buffer, fileSampleRate, true, transScale, tonalScale, layerScale);
        return;
    }

    transientChain.process(transientBlockBuffer);
    tonalChain.process(tonalBlockBuffer);
    layerChain.process(layerBlockBuffer);

    laneMixProcessors[0].processInPlace(transientBlockBuffer, getLaneMixParams(1));
    laneMixProcessors[1].processInPlace(tonalBlockBuffer,     getLaneMixParams(2));
    laneMixProcessors[2].processInPlace(layerBlockBuffer,     getLaneMixParams(3));
    autoDuckFollower.applySidechain(transientBlockBuffer, tonalBlockBuffer, layerBlockBuffer,
        getTonalDuck(), getTonalDuckRelMs(), getLayerDuck(), getLayerDuckRelMs());

    // ⑥ SmoothedValue によるジッパーノイズ防止 (SOLO 優先・通常時 MUTE 反映)
    {
        const int soloNow = currentSoloMode.load(std::memory_order_relaxed);
        const bool playTrans = (soloNow == 0) ? !isLaneMuted(1) : (soloNow == 1);
        const bool playTonal = (soloNow == 0) ? !isLaneMuted(2) : (soloNow == 2);
        const bool playLayer = (soloNow == 0) ? !isLaneMuted(3) : (soloNow == 3);
        const float transTargetGain = playTrans ? std::pow(10.0f, apvts.getRawParameterValue("transMixGain")->load() / 20.0f) : 0.0f;
        const float tonalTargetGain = playTonal ? std::pow(10.0f, apvts.getRawParameterValue("tonalMixGain")->load() / 20.0f) : 0.0f;
        const float layerTargetGain = playLayer ? std::pow(10.0f, apvts.getRawParameterValue("layerGain")->load() / 20.0f) : 0.0f;

        smoothedTransGain.setTargetValue(transTargetGain);
        smoothedTonalGain.setTargetValue(tonalTargetGain);
        smoothedLayerGain.setTargetValue(layerTargetGain);

        for (int sample = 0; sample < numSamples; ++sample)
        {
            const float tg = smoothedTransGain.getNextValue();
            const float ng = smoothedTonalGain.getNextValue();
            const float lg = smoothedLayerGain.getNextValue();

            outL[sample] = (transL[sample] * tg) + (tonalL[sample] * ng) + (layerL[sample] * lg);
            if (outR != nullptr && transR != nullptr && tonalR != nullptr && layerR != nullptr)
            {
                outR[sample] = (transR[sample] * tg) + (tonalR[sample] * ng) + (layerR[sample] * lg);
            }
        }
    }

    fullMixChain.process(buffer);

    for (int l = 0; l < 4; ++l)
    {
        if (exportLanes[l].state.load() == ExportRecordingCore::State::Recording)
        {
            int wPos = exportLanes[l].writePos;
            int space = exportLanes[l].buffer.getNumSamples() - wPos;
            int toWrite = std::min(numSamples, space);

            if (toWrite > 0)
            {
                const juce::AudioBuffer<float>* srcBuf = nullptr;
                if (l == 0) srcBuf = &buffer;
                if (l == 1) srcBuf = &transientBlockBuffer;
                if (l == 2) srcBuf = &tonalBlockBuffer;
                if (l == 3) srcBuf = &layerBlockBuffer;

                for (int ch = 0; ch < 2; ++ch)
                {
                    int srcCh = std::min(ch, srcBuf->getNumChannels() - 1);
                    exportLanes[l].buffer.copyFrom(ch, wPos, *srcBuf, srcCh, 0, toWrite);
                }
                exportLanes[l].writePos += toWrite;
            }

            bool isSilent = true;
            const juce::AudioBuffer<float>* checkBuf = (l == 0) ? &buffer : ((l == 1) ? &transientBlockBuffer : ((l == 2) ? &tonalBlockBuffer : &layerBlockBuffer));
            for (int ch = 0; ch < 2; ++ch)
            {
                int srcCh = std::min(ch, checkBuf->getNumChannels() - 1);
                const float* ptr = checkBuf->getReadPointer(srcCh);
                for (int s = 0; s < numSamples; ++s)
                {
                    if (std::abs(ptr[s]) > 1e-4f) { isSilent = false; break; }
                }
                if (!isSilent) break;
            }

            bool shouldStop = false;
            if (l == 1)
            {
                const bool useTimeGate = (getSeparationMode() == SeparationMode::TimeDomain);
                float transHoldSamples = ((clickHold + clickCurve) / 1000.0f) * static_cast<float>(fileSampleRate);
                if (useTimeGate && activeVoice.clickReadIndex >= transHoldSamples && isSilent) shouldStop = true;
                if (!activeVoice.isActive && isSilent) shouldStop = true;
            }
            else
            {
                if (exportLanes[l].isNoteOffTriggered && isSilent && !activeVoice.isActive) shouldStop = true;
                if (!activeVoice.isActive && isSilent) shouldStop = true;
            }

            if (exportLanes[l].writePos >= static_cast<int>(5.5 * currentSampleRate)) shouldStop = true;

            if (shouldStop)
            {
                // RT安全: ファイルI/Oをオーディオスレッドから排除。
                // PendingWrite に遷移し、メッセージスレッド（timerCallback）で書き出す。
                exportLanes[l].state.store(ExportRecordingCore::State::PendingWrite);
            }
        }
    }

    // スマートブラウザの試聴音声を最下流へ加算（エクスポート録音には混入させない）
    auditionPlayer.processAndMix(buffer);
    updateLiveTelemetryRT(buffer, fileSampleRate, false, transScale, tonalScale, layerScale);
}

void AnatomyAudioProcessor::updateLiveTelemetryRT(const juce::AudioBuffer<float>& outBuf,
                                                  double fileSr, bool isBefore,
                                                  float transScale, float tonalScale, float layerScale) noexcept
{
    const int nCh = outBuf.getNumChannels();
    const int nSmp = outBuf.getNumSamples();
    float pkL = 0.0f, pkR = 0.0f;
    if (nCh > 0 && nSmp > 0)
    {
        const float* pL = outBuf.getReadPointer(0);
        const float* pR = (nCh > 1) ? outBuf.getReadPointer(1) : pL;
        for (int i = 0; i < nSmp; ++i)
        {
            const float al = std::abs(pL[i]);
            const float ar = std::abs(pR[i]);
            if (al > pkL) pkL = al;
            if (ar > pkR) pkR = ar;
        }
    }

    auto atomicMaxStore = [](std::atomic<float>& dst, float v) noexcept {
        float cur = dst.load(std::memory_order_relaxed);
        while (v > cur && !dst.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
    };
    atomicMaxStore(meterPeakL, pkL);
    atomicMaxStore(meterPeakR, pkR);

    const VoiceState* telVoice = activeVoice.isActive ? &activeVoice : nullptr;
    double latOff = 0.0;
    if (getSeparationMode() == SeparationMode::Sampler)
    {
        uint64_t bestStamp = 0;
        telVoice = nullptr;
        for (const auto& sv : samplerVoices)
        {
            if (sv.core.isActive && sv.ageStamp >= bestStamp)
            {
                bestStamp = sv.ageStamp;
                telVoice = &sv.core;
                latOff = sv.usingStretch ? static_cast<double>(sv.activeLatency) : 0.0;
            }
        }
    }

    if (telVoice != nullptr && fileSr > 0.0)
    {
        const double msPerSmp = 1000.0 / fileSr;
        const auto* sd = telVoice->sampleData;
        const float effTransScale = (!isBefore && sd != nullptr && !sd->isTransPitchBaked()) ? transScale : 1.0f;
        const float effTonalScale = (!isBefore && sd != nullptr && !sd->isTonalPitchBaked()) ? tonalScale : 1.0f;
        const float effLayerScale = (!isBefore && sd != nullptr && !sd->isLayerPitchBaked()) ? layerScale : 1.0f;

        const double fmStartMs = (fullMixEndOffsetMs.load(std::memory_order_relaxed) > 0.0f)
                               ? static_cast<double>(fullMixStartOffsetMs.load(std::memory_order_relaxed))
                               : 0.0;
        const double minClickIdx = (fmStartMs * 0.001) * fileSr;
        double adjClickIdx = std::max(minClickIdx, telVoice->clickReadIndex - latOff);
        // Stretch モードのレイテンシ補正時にループ開始より左へ飛び出すのを抑止
        if (getSeparationMode() == SeparationMode::Sampler && isSamplerLoopEnabled() && telVoice->hasEnteredLoop)
        {
            double refMs = 0.0, lsMs = 0.0, leMs = 0.0, xfMs = 0.0;
            if (getSamplerLoopBoundsMs(refMs, lsMs, leMs, xfMs))
            {
                const double lpStartIdx = (lsMs * 0.001) * fileSr;
                const double lpEndIdx   = (leMs * 0.001) * fileSr;
                if (adjClickIdx < lpStartIdx && lpEndIdx > lpStartIdx)
                    adjClickIdx += (lpEndIdx - lpStartIdx);
            }
        }
        const double adjSusIdx   = telVoice->sustainReadIndex - latOff;
        const double adjLayIdx   = telVoice->layerReadIndex - latOff;

        const float fullMs = static_cast<float>(adjClickIdx * msPerSmp);
        const float trMs   = transStartOffsetMs.load(std::memory_order_relaxed)
                           + static_cast<float>(adjClickIdx * static_cast<double>(effTransScale) * msPerSmp);
        const float toMs   = (adjSusIdx >= 0.0)
                           ? (tonalStartOffsetMs.load(std::memory_order_relaxed)
                              + static_cast<float>(adjSusIdx * static_cast<double>(effTonalScale) * msPerSmp))
                           : -1.0f;
        const float lyMs   = (adjLayIdx >= 0.0 && sd != nullptr && sd->getLayerBuffer().getNumSamples() > 0)
                           ? (layerStartOffsetMs.load(std::memory_order_relaxed)
                              + static_cast<float>(adjLayIdx * static_cast<double>(effLayerScale) * msPerSmp))
                           : -1.0f;

        livePlayheadMs[0].store(fullMs, std::memory_order_relaxed);
        livePlayheadMs[1].store(trMs,   std::memory_order_relaxed);
        livePlayheadMs[2].store(toMs,   std::memory_order_relaxed);
        livePlayheadMs[3].store(lyMs,   std::memory_order_relaxed);
        liveVoiceActive.store(true, std::memory_order_relaxed);
    }
    else
    {
        for (int i = 0; i < 4; ++i)
            livePlayheadMs[i].store(-1.0f, std::memory_order_relaxed);
        liveVoiceActive.store(false, std::memory_order_relaxed);
    }
}

bool AnatomyAudioProcessor::getSamplerLoopBoundsMs(double& outRefTotalMs, double& outLsMs, double& outLeMs, double& outXfMs) const noexcept
{
    const int refSmp = canonicalLoopRefSamples.load(std::memory_order_relaxed);
    const double baseSr = (fileSampleRate > 0.0) ? fileSampleRate : 44100.0;
    if (refSmp < 64)
        return false;

    const double maxLenD = static_cast<double>(refSmp);
    const double fmS = fullMixStartOffsetMs.load(std::memory_order_relaxed);
    const double fmE = fullMixEndOffsetMs.load(std::memory_order_relaxed);
    const double smpStart = (fmE > 0.0f && fmS > 0.0f)
                          ? juce::jlimit(0.0, std::max(0.0, maxLenD - 33.0), (fmS * 0.001) * baseSr)
                          : 0.0;
    const double smpEndLoop = (fmE > 0.0f)
                            ? juce::jlimit(smpStart + 32.0, std::max(smpStart + 32.0, maxLenD - 1.0), (fmE * 0.001) * baseSr)
                            : (maxLenD - 1.0);

    const double lsRatio = juce::jlimit(0.0, 0.998, static_cast<double>(getSamplerLoopStart()));
    const double leRatio = juce::jlimit(0.002, 1.0, static_cast<double>(getSamplerLoopEnd()));
    const double xfRatio = juce::jlimit(0.0, 0.45, static_cast<double>(getSamplerLoopXfade()));

    const double lpStart = juce::jlimit(smpStart, std::max(smpStart, smpEndLoop - 32.0), maxLenD * lsRatio);
    const double lpEnd   = juce::jlimit(std::min(smpEndLoop, lpStart + 32.0), smpEndLoop, maxLenD * leRatio);
    const double lpLen   = std::max(32.0, lpEnd - lpStart);
    const double xfadeLen = (xfRatio <= 0.0005) ? 0.0 : juce::jlimit(8.0, lpLen * 0.5, lpLen * xfRatio);

    const double msPerSmp = 1000.0 / baseSr;
    outRefTotalMs = maxLenD * msPerSmp;
    outLsMs       = lpStart * msPerSmp;
    outLeMs       = lpEnd   * msPerSmp;
    outXfMs       = xfadeLen * msPerSmp;
    return true;
}

void AnatomyAudioProcessor::generateVoiceSample(VoiceState& voice,
    float& outTransL, float& outTransR, float& outTonalL, float& outTonalR, float& outLayerL, float& outLayerR,
    float clickHold, float clickCurve, float transScale, float tonalScale, double hostSampleRate, int soloOverride, const SamplerModParams* samplerMod) noexcept
{
    outTransL = 0.0f; outTransR = 0.0f; outTonalL = 0.0f; outTonalR = 0.0f; outLayerL = 0.0f; outLayerR = 0.0f;
    if (voice.sampleData == nullptr) return;

    const auto* sd = voice.sampleData;
    const int effectiveSolo = (soloOverride >= 0) ? soloOverride : currentSoloMode.load(std::memory_order_acquire);

    const bool isBefore = beforeAfterBypasser.julesIsBeforeBypassed();
    const bool hasCustomTrans = sd->isCustomTrans();
    const bool hasCustomTonal = sd->isCustomTonal();
    const bool isTimeMode     = (sd->getSeparationMode() == SeparationMode::TimeDomain);
    const double baseSr       = sd->getSampleRate();

    const auto& rawBuf       = sd->getRawInputBuffer();
    const auto& origTransBuf = sd->getOrigTransBuffer();
    const auto& origTonalBuf = sd->getOrigTonalBuffer();
    const auto& clickBuf     = sd->getClickBuffer();
    const auto& sustainBuf   = sd->getSustainBuffer();
    const auto& layerBuf     = sd->getLayerBuffer();

    float transStartSamples = (transStartOffsetMs / 1000.0f) * static_cast<float>(baseSr);
    float transEndSamples   = (transEndOffsetMs / 1000.0f) * static_cast<float>(baseSr);
    // cos²フェード区間を含めたトランジェント持続時間 (TimeDomainモード時のみ有効)
    float transHoldSamples  = ((clickHold + clickCurve) / 1000.0f) * static_cast<float>(baseSr);

    float tonalStartSamples = (tonalStartOffsetMs / 1000.0f) * static_cast<float>(baseSr);
    float tonalEndSamples   = (tonalEndOffsetMs / 1000.0f) * static_cast<float>(baseSr);

    double exactClickIdx = transStartSamples + voice.clickReadIndex;
    double exactSustainIdx = tonalStartSamples + voice.sustainReadIndex;

    // 4点 Hermite 3次補間読み取りラムダ（エイリアシング完全排除・超高忠実度）
    auto readInterpolated = [](const juce::AudioBuffer<float>& buf, int ch, double idx) noexcept -> float
        {
            const int maxSmp = buf.getNumSamples();
            if (maxSmp <= 0 || idx < 0.0) return 0.0f;
            if (idx >= static_cast<double>(maxSmp - 1)) return 0.0f;
            const int i0 = static_cast<int>(idx);
            const float frac = static_cast<float>(idx - static_cast<double>(i0));

            const int im1 = std::max(0, i0 - 1);
            const int i1  = std::min(i0 + 1, maxSmp - 1);
            const int i2  = std::min(i0 + 2, maxSmp - 1);

            const float* data = buf.getReadPointer(ch);
            const float ym1 = data[im1], y0 = data[i0], y1 = data[i1], y2 = data[i2];
            const float c0 = y0;
            const float c1 = 0.5f * (y1 - ym1);
            const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
            const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
            return ((c3 * frac + c2) * frac + c1) * frac + c0;
        };

    // Phase 4: Sampler Pitch Envelope & Crossfade Loop 計算 (samplerMod == nullptr 時は完全バイパス)
    double advanceStep = voice.pitchRatio;
    bool loopActive = false;
    double smpEndLoop = 0.0, lpStart = 0.0, lpEnd = 0.0, xfadeLen = 0.0;
    bool isXfade = false;
    float xfFadeOut = 1.0f, xfFadeIn = 0.0f;
    double xfBackOffset = 0.0;

    if (samplerMod != nullptr)
    {
        if (std::abs(samplerMod->pitchEnvAmtSt) >= 0.01f)
        {
            const float decTau = std::max(1.0f, static_cast<float>(samplerMod->pitchEnvDecMs * 0.001 / 3.5 * std::max(1000.0, hostSampleRate)));
            const float envSt = samplerMod->pitchEnvAmtSt * std::exp(-static_cast<float>(voice.elapsedSamples) / decTau);
            if (std::abs(envSt) >= 0.002f)
                advanceStep = voice.pitchRatio * std::pow(2.0, static_cast<double>(envSt) / 12.0);
        }

        if (samplerMod->loopOn)
        {
            const int maxBufLen = std::max({ rawBuf.getNumSamples(), clickBuf.getNumSamples(), sustainBuf.getNumSamples() });
            if (maxBufLen >= 64)
            {
                const double smpStart = (fullMixEndOffsetMs > 0.0f && fullMixStartOffsetMs > 0.0f)
                                      ? juce::jlimit(0.0, static_cast<double>(maxBufLen - 33), (static_cast<double>(fullMixStartOffsetMs) * 0.001) * baseSr)
                                      : 0.0;
                smpEndLoop = (fullMixEndOffsetMs > 0.0f)
                           ? juce::jlimit(smpStart + 32.0, static_cast<double>(maxBufLen - 1), (static_cast<double>(fullMixEndOffsetMs) * 0.001) * baseSr)
                           : static_cast<double>(maxBufLen - 1);
                lpStart = juce::jlimit(smpStart, std::max(smpStart, smpEndLoop - 32.0), static_cast<double>(maxBufLen) * samplerMod->loopStartRatio);
                lpEnd   = juce::jlimit(std::min(smpEndLoop, lpStart + 32.0), smpEndLoop, static_cast<double>(maxBufLen) * samplerMod->loopEndRatio);
                const double lpLen = std::max(32.0, lpEnd - lpStart);
                const double xfRatio = static_cast<double>(juce::jlimit(0.0f, 0.45f, samplerMod->loopXfadeRatio));
                xfadeLen = (xfRatio <= 0.0005) ? 0.0 : juce::jlimit(8.0, lpLen * 0.5, lpLen * xfRatio);
                loopActive = true;

                // PicoSampler 準拠: 初回パスは Start -> End、到達後に L-Start .. L-End ループへ入る
                if (!voice.hasEnteredLoop)
                {
                    if (voice.clickReadIndex >= smpEndLoop)
                    {
                        const double span = std::max(1.0, smpEndLoop - lpStart);
                        while (voice.clickReadIndex >= smpEndLoop)
                        {
                            voice.clickReadIndex   -= span;
                            voice.sustainReadIndex -= span;
                            voice.layerReadIndex   -= span;
                        }
                        voice.hasEnteredLoop = true;
                    }
                }
                else
                {
                    const double span = std::max(1.0, lpEnd - lpStart);
                    while (voice.clickReadIndex >= lpEnd)
                    {
                        voice.clickReadIndex   -= span;
                        voice.sustainReadIndex -= span;
                        voice.layerReadIndex   -= span;
                    }
                }

                // 等電力 cos/sin クロスフェード区間判定
                const double boundary = voice.hasEnteredLoop ? lpEnd : smpEndLoop;
                if (xfadeLen >= 8.0 && voice.clickReadIndex >= (boundary - xfadeLen))
                {
                    const float xfT = juce::jlimit(0.0f, 1.0f, static_cast<float>((voice.clickReadIndex - (boundary - xfadeLen)) / xfadeLen));
                    xfFadeOut    = std::cos(xfT * juce::MathConstants<float>::halfPi);
                    xfFadeIn     = std::sin(xfT * juce::MathConstants<float>::halfPi);
                    xfBackOffset = boundary - lpStart;
                    isXfade      = true;
                }

                exactClickIdx   = transStartSamples + voice.clickReadIndex;
                exactSustainIdx = tonalStartSamples + voice.sustainReadIndex;
            }
        }
    }

    auto readLoopStereo = [&](const juce::AudioBuffer<float>& buf, double idx, float& oL, float& oR) noexcept {
        oL = readInterpolated(buf, 0, idx);
        oR = (buf.getNumChannels() > 1) ? readInterpolated(buf, 1, idx) : oL;
        if (isXfade && xfBackOffset > 0.0)
        {
            const double inIdx = idx - xfBackOffset;
            if (inIdx >= 0.0 && inIdx < static_cast<double>(buf.getNumSamples() - 1))
            {
                const float iL = readInterpolated(buf, 0, inIdx);
                const float iR = (buf.getNumChannels() > 1) ? readInterpolated(buf, 1, inIdx) : iL;
                oL = oL * xfFadeOut + iL * xfFadeIn;
                oR = oR * xfFadeOut + iR * xfFadeIn;
            }
        }
    };

    if (isBefore)
    {
        int soloMode = effectiveSolo;
        float voiceGain = voice.triggerVelocity * voice.releaseGain;

        // Before (Soloなし = 完全原音再生)
        if (soloMode == 0)
        {
            double rawIdx = voice.clickReadIndex;
            if (rawBuf.getNumSamples() > 0 && rawIdx >= 0.0 && rawIdx < static_cast<double>(rawBuf.getNumSamples() - 1))
            {
                float rawL = 0.0f, rawR = 0.0f;
                readLoopStereo(rawBuf, rawIdx, rawL, rawR);
                outTransL = rawL * 0.5f * voiceGain; outTransR = rawR * 0.5f * voiceGain;
                outTonalL = rawL * 0.5f * voiceGain; outTonalR = rawR * 0.5f * voiceGain;
            }
        }
        else
        {
            // Solo+Before = オリジナル分離波形再生 (Customは無視)
            if (soloMode == 1 && origTransBuf.getNumSamples() > 0 && exactClickIdx >= 0.0 && exactClickIdx < static_cast<double>(origTransBuf.getNumSamples() - 1))
            {
                float l = readInterpolated(origTransBuf, 0, exactClickIdx);
                float r = origTransBuf.getNumChannels() > 1 ? readInterpolated(origTransBuf, 1, exactClickIdx) : l;
                outTransL = l * voiceGain;
                outTransR = r * voiceGain;
            }
            if (soloMode == 2 && origTonalBuf.getNumSamples() > 0 && exactSustainIdx >= 0.0 && exactSustainIdx < static_cast<double>(origTonalBuf.getNumSamples() - 1))
            {
                outTonalL = readInterpolated(origTonalBuf, 0, exactSustainIdx) * voiceGain;
                outTonalR = (origTonalBuf.getNumChannels() > 1
                    ? readInterpolated(origTonalBuf, 1, exactSustainIdx) : outTonalL) * voiceGain;
            }
        }

        // Before モードでも Layer 音声を加算（Soloで除外されていない場合）
        bool hasCustomLayer = sd->isCustomLayer() && (layerBuf.getNumSamples() > 0);
        if (hasCustomLayer && soloMode != 1 && soloMode != 2)
        {
            float layerStartSamples = (layerStartOffsetMs / 1000.0f) * static_cast<float>(baseSr);
            float layerPitchVal = apvts.getRawParameterValue("layerPitch")->load();
            float effLayerScale = sd->isLayerPitchBaked() ? 1.0f : std::pow(2.0f, layerPitchVal / 12.0f);
            double exactLayerIdx = layerStartSamples + ((voice.layerReadIndex >= 0.0)
                                                        ? (voice.layerReadIndex * static_cast<double>(effLayerScale))
                                                        : voice.layerReadIndex);
            if (exactLayerIdx >= 0.0 && exactLayerIdx < static_cast<double>(layerBuf.getNumSamples() - 1))
            {
                float l = readInterpolated(layerBuf, 0, exactLayerIdx);
                float r = layerBuf.getNumChannels() > 1 ? readInterpolated(layerBuf, 1, exactLayerIdx) : l;
                outLayerL = l * voiceGain;
                outLayerR = r * voiceGain;
            }
            voice.layerReadIndex += advanceStep;
        }

        // PicoSampler 準拠: Start 位置が波形の途中でも確実に効く 2.0ms raised-cosine フェードイン
        const double declickLenSmp = std::max(16.0, 0.002 * std::max(1000.0, hostSampleRate));
        if (voice.elapsedSamples < declickLenSmp)
        {
            const float t = static_cast<float>(std::max(0.0, voice.elapsedSamples / declickLenSmp));
            const float declickAtk = 0.5f - 0.5f * std::cos(t * juce::MathConstants<float>::pi);
            outTransL *= declickAtk; outTransR *= declickAtk;
            outTonalL *= declickAtk; outTonalR *= declickAtk;
            outLayerL *= declickAtk; outLayerR *= declickAtk;
        }

        voice.clickReadIndex += advanceStep;
        voice.sustainReadIndex += advanceStep;
        voice.elapsedSamples += 1.0;
        return;
    }

    float tInMs = 0.0f, tOutMs = 0.0f, tInTension = 0.0f, tOutTension = 0.0f;
    getFadeForUI(1, tInMs, tOutMs, tInTension, tOutTension);
    float oInMs = 0.0f, oOutMs = 0.0f, oInTension = 0.0f, oOutTension = 0.0f;
    getFadeForUI(2, oInMs, oOutMs, oInTension, oOutTension);
    float lInMs = 0.0f, lOutMs = 0.0f, lInTension = 0.0f, lOutTension = 0.0f;
    getFadeForUI(3, lInMs, lOutMs, lInTension, lOutTension);

    float tInSmp = (tInMs / 1000.0f) * static_cast<float>(baseSr);
    float tOutSmp = (tOutMs / 1000.0f) * static_cast<float>(baseSr);
    float oInSmp = (oInMs / 1000.0f) * static_cast<float>(baseSr);
    float oOutSmp = (oOutMs / 1000.0f) * static_cast<float>(baseSr);
    float lInSmp = (lInMs / 1000.0f) * static_cast<float>(baseSr);
    float lOutSmp = (lOutMs / 1000.0f) * static_cast<float>(baseSr);

    // V1.3.7 統一ピッチ再生コア:
    // - Stretch モード: Signalsmith Stretch でオフライン・プレベイク済みの遅延 0 バッファを 1.0x 等速再生
    // - Resample モード: 4 点 Hermite 3 次補間でリアルタイムに速度倍率適用 (遅延 0・アタック鋭さ 100% 維持)
    // カスタム差し替え / オリジナル分離の区別なく SharedSampleData のイミュータブルバッファから RT 安全に読み出す
    const float layerPitchVal = apvts.getRawParameterValue("layerPitch")->load();
    const float layerScale = std::pow(2.0f, layerPitchVal / 12.0f);

    const float effTransScale = sd->isTransPitchBaked() ? 1.0f : transScale;
    const float effTonalScale = sd->isTonalPitchBaked() ? 1.0f : tonalScale;
    const float effLayerScale = sd->isLayerPitchBaked() ? 1.0f : layerScale;

    const double effClickPos = static_cast<double>(transStartSamples)
                             + (voice.clickReadIndex * static_cast<double>(effTransScale));
    const double effSustainPos = static_cast<double>(tonalStartSamples)
                               + ((voice.sustainReadIndex >= 0.0)
                                   ? (voice.sustainReadIndex * static_cast<double>(effTonalScale))
                                   : voice.sustainReadIndex);

    const bool hasCustomLayer = sd->isCustomLayer() && (layerBuf.getNumSamples() > 0);
    const float layerStartSamples = (layerStartOffsetMs / 1000.0f) * static_cast<float>(baseSr);
    const float layerEndSamples = (layerEndOffsetMs > 0.0f)
        ? ((layerEndOffsetMs / 1000.0f) * static_cast<float>(baseSr))
        : (hasCustomLayer ? static_cast<float>(layerBuf.getNumSamples()) : 0.0f);
    const double effLayerPos = static_cast<double>(layerStartSamples)
                             + ((voice.layerReadIndex >= 0.0)
                                 ? (voice.layerReadIndex * static_cast<double>(effLayerScale))
                                 : voice.layerReadIndex);

    auto getFadeGain = [&](double exactIdx, float startSmp, float endSmp, float inSmp, float outSmp, float inTen, float outTen) -> float {
        if (exactIdx < startSmp || exactIdx >= endSmp) return 0.0f;
        float gain = 1.0f;
        float passed = static_cast<float>(exactIdx - startSmp);
        float remain = static_cast<float>(endSmp - exactIdx);

        if (inSmp > 0.0f && passed < inSmp)
            gain *= calculateFadeGain(passed / inSmp, inTen);

        if (outSmp > 0.0f && remain < outSmp)
            gain *= calculateFadeGain(remain / outSmp, outTen);

        return gain;
    };

    const float transGain = getFadeGain(effClickPos, transStartSamples, transEndSamples, tInSmp, tOutSmp, tInTension, tOutTension);
    const float tonalGain = getFadeGain(effSustainPos, tonalStartSamples, tonalEndSamples, oInSmp, oOutSmp, oInTension, oOutTension);
    const float layerGain = getFadeGain(effLayerPos, layerStartSamples, layerEndSamples, lInSmp, lOutSmp, lInTension, lOutTension);

    const float voiceEnv = voice.triggerVelocity * voice.releaseGain;

    // 1. Transient 音声生成 (オリジナル分離・カスタム差し替え共通)
    const bool transGateOpen = (transGain > 0.0f)
                            && (!isTimeMode || hasCustomTrans || (voice.clickReadIndex * static_cast<double>(effTransScale) < transHoldSamples));
    if (transGateOpen && effectiveSolo != 2 && effectiveSolo != 3
        && clickBuf.getNumSamples() > 0
        && effClickPos >= 0.0 && effClickPos < static_cast<double>(clickBuf.getNumSamples() - 1))
    {
        float l = 0.0f, r = 0.0f;
        readLoopStereo(clickBuf, effClickPos, l, r);
        outTransL = l * transGain * voiceEnv;
        outTransR = r * transGain * voiceEnv;
    }

    // 2. Tonal 音声生成 (オリジナル分離・カスタム差し替え共通)
    if (tonalGain > 0.0f && effectiveSolo != 1 && effectiveSolo != 3
        && sustainBuf.getNumSamples() > 0
        && effSustainPos >= 0.0 && effSustainPos < static_cast<double>(sustainBuf.getNumSamples() - 1))
    {
        float l = 0.0f, r = 0.0f;
        readLoopStereo(sustainBuf, effSustainPos, l, r);
        outTonalL = l * tonalGain * voiceEnv;
        outTonalR = r * tonalGain * voiceEnv;
    }

    // 3. Layer 音声生成
    if (hasCustomLayer && layerGain > 0.0f && effectiveSolo != 1 && effectiveSolo != 2
        && effLayerPos >= 0.0 && effLayerPos < static_cast<double>(layerBuf.getNumSamples() - 1))
    {
        float l = 0.0f, r = 0.0f;
        readLoopStereo(layerBuf, effLayerPos, l, r);
        outLayerL = l * layerGain * voiceEnv;
        outLayerR = r * layerGain * voiceEnv;
    }

    // ノートオン時の 2.0ms raised-cosine エッジフェードイン (Start オフセット位置に関わらず確実に適用)
    const double declickLenSmp = std::max(16.0, 0.002 * std::max(1000.0, hostSampleRate));
    if (voice.elapsedSamples < declickLenSmp)
    {
        const float t = static_cast<float>(std::max(0.0, voice.elapsedSamples / declickLenSmp));
        const float declickAtk = 0.5f - 0.5f * std::cos(t * juce::MathConstants<float>::pi);
        outTransL *= declickAtk; outTransR *= declickAtk;
        outTonalL *= declickAtk; outTonalR *= declickAtk;
        outLayerL *= declickAtk; outLayerR *= declickAtk;
    }

    // FullMix Start/End トリム & FullMix FadeIn/FadeOut カーブ適用
    if (fullMixEndOffsetMs > 0.0f)
    {
        const double curMs = (voice.clickReadIndex / baseSr) * 1000.0;
        const float fStartMs = fullMixStartOffsetMs.load(std::memory_order_relaxed);
        const float fEndMs   = fullMixEndOffsetMs.load(std::memory_order_relaxed);
        if (curMs < fStartMs || curMs >= fEndMs)
        {
            outTransL = 0.0f; outTransR = 0.0f;
            outTonalL = 0.0f; outTonalR = 0.0f;
            outLayerL = 0.0f; outLayerR = 0.0f;
        }
        else
        {
            float fInMs = 0.0f, fOutMs = 0.0f, fInTen = 0.0f, fOutTen = 0.0f;
            getFadeForUI(0, fInMs, fOutMs, fInTen, fOutTen);
            float fGain = 1.0f;
            const double passedMs = curMs - static_cast<double>(fStartMs);
            const double remMs    = static_cast<double>(fEndMs) - curMs;

            if (fInMs > 0.05f && passedMs < static_cast<double>(fInMs))
                fGain *= calculateFadeGain(static_cast<float>(passedMs / static_cast<double>(fInMs)), fInTen);

            if (fOutMs > 0.05f && remMs < static_cast<double>(fOutMs))
                fGain *= calculateFadeGain(static_cast<float>(remMs / static_cast<double>(fOutMs)), fOutTen);
            else if (!loopActive && fOutMs <= 0.05f && remMs < 3.0)
            {
                // PicoSampler edgeFadeOutMs=3.0 準拠 raised-cosine 終端フェード (ループ時はクロスフェードが担当するためスキップ)
                const float t = static_cast<float>(juce::jlimit(0.0, 1.0, remMs / 3.0));
                fGain *= 0.5f - 0.5f * std::cos(t * juce::MathConstants<float>::pi);
            }

            outTransL *= fGain; outTransR *= fGain;
            outTonalL *= fGain; outTonalR *= fGain;
            outLayerL *= fGain; outLayerR *= fGain;
        }
    }

    voice.clickReadIndex   += advanceStep;
    voice.sustainReadIndex += advanceStep;
    voice.layerReadIndex   += advanceStep;
    voice.elapsedSamples   += 1.0;
}

void AnatomyAudioProcessor::setOffsetsFromUI(int laneIndex, float startMs, float endMs, bool triggerRender) noexcept
{
    // ScopedLock(lock) を完全撤廃: 各オフセット変数および Replacer はロックフリーな atomic であり、
    // UIスレッドがマウスドラッグ中にロック待ちでフリーズ（DAWハングアップ）するのを防止
    bool changed = false;
    if (laneIndex == 0)
    {
        if (std::abs(fullMixStartOffsetMs.load(std::memory_order_relaxed) - startMs) > 0.001f ||
            std::abs(fullMixEndOffsetMs.load(std::memory_order_relaxed) - endMs) > 0.001f)
            changed = true;
        fullMixStartOffsetMs.store(startMs, std::memory_order_release);
        fullMixEndOffsetMs.store(endMs, std::memory_order_release);
    }
    else if (laneIndex == 1)
    {
        if (std::abs(transStartOffsetMs.load(std::memory_order_relaxed) - startMs) > 0.001f ||
            std::abs(transEndOffsetMs.load(std::memory_order_relaxed) - endMs) > 0.001f)
            changed = true;
        transStartOffsetMs.store(startMs, std::memory_order_release);
        transEndOffsetMs.store(endMs, std::memory_order_release);
        customTransientReplacer.setStartOffsetMs(startMs);
        customTransientReplacer.setEndOffsetMs(endMs);
    }
    else if (laneIndex == 2)
    {
        if (std::abs(tonalStartOffsetMs.load(std::memory_order_relaxed) - startMs) > 0.001f ||
            std::abs(tonalEndOffsetMs.load(std::memory_order_relaxed) - endMs) > 0.001f)
            changed = true;
        tonalStartOffsetMs.store(startMs, std::memory_order_release);
        tonalEndOffsetMs.store(endMs, std::memory_order_release);
        customTonalReplacer.setStartOffsetMs(startMs);
        customTonalReplacer.setEndOffsetMs(endMs);
    }
    else if (laneIndex == 3)
    {
        if (std::abs(layerStartOffsetMs.load(std::memory_order_relaxed) - startMs) > 0.001f ||
            std::abs(layerEndOffsetMs.load(std::memory_order_relaxed) - endMs) > 0.001f)
            changed = true;
        layerStartOffsetMs.store(startMs, std::memory_order_release);
        layerEndOffsetMs.store(endMs, std::memory_order_release);
        customLayerReplacer.setStartOffsetMs(startMs);
        customLayerReplacer.setEndOffsetMs(endMs);
    }
    if (triggerRender && changed)
        offlineMixRenderer.triggerRender();
}

    int AnatomyAudioProcessor::snapToZeroCrossing(const juce::AudioBuffer<float>& buffer, int targetSample) noexcept
    {
        const int totalSamples = buffer.getNumSamples();
        if (totalSamples <= 0 || buffer.getNumChannels() <= 0) return targetSample;

        const float* data = buffer.getReadPointer(0);
        int bestSample = targetSample;
        float minAbsVal = 1e9f;
        const int searchRange = 150;
        const int startS = std::max(0, targetSample - searchRange);
        const int endS = std::min(totalSamples - 1, targetSample + searchRange);

        for (int s = startS; s <= endS; ++s)
        {
            float val = std::abs(data[s]);
            if (val < minAbsVal)
            {
                minAbsVal = val;
                bestSample = s;
            }
        }
        return bestSample;
    }

    void AnatomyAudioProcessor::parameterChanged(const juce::String& paramID, float newValue)
    {
        if (paramID == "sepMode")
        {
            const auto newMode = getSeparationMode();
            if (newMode != SeparationMode::Sampler && newMode != lastSeparatedMode)
            {
                hasDebouncedReanalysis.store(false, std::memory_order_release);
                needsReanalysis.store(true, std::memory_order_release);
            }
            return;
        }
        if (paramID == "clickLength" || paramID == "clickCurve")
        {
            if (getSeparationMode() != SeparationMode::Sampler)
            {
                hasDebouncedReanalysis.store(false, std::memory_order_release);
                needsReanalysis.store(true, std::memory_order_release);
            }
        }
        else if (paramID == "hybridSplit" || paramID == "hybridFocus" || paramID == "hybridNoise" || paramID == "hybridTight")
        {
            if (getSeparationMode() == SeparationMode::Hybrid4D)
            {
                pendingReanalysisTimeMs.store(juce::Time::currentTimeMillis(), std::memory_order_relaxed);
                hasDebouncedReanalysis.store(true, std::memory_order_release);
            }
        }
        else if (paramID == "transPitch" || paramID == "transPitchMode")
        {
            requestPitchBake(1, paramID == "transPitchMode");
        }
        else if (paramID == "tonalPitch" || paramID == "tonalPitchMode")
        {
            requestPitchBake(2, paramID == "tonalPitchMode");
        }
        else if (paramID == "layerPitch" || paramID == "layerPitchMode")
        {
            requestPitchBake(3, paramID == "layerPitchMode");
        }
        else if (paramID == "transReverse" || paramID == "tonalReverse" || paramID == "layerReverse")
        {
            pendingReverseRefresh.store(true, std::memory_order_release);
            return;
        }

        // XO リンク同期処理 (S1 と S2 のクロスオーバー周波数を双方向で完全同期)
        if (!isSyncingXover.load(std::memory_order_relaxed))
        {
            if (paramID.endsWith("OttLowMidXOver"))
            {
                juce::String pre = paramID.upToFirstOccurrenceOf("OttLowMidXOver", false, false);
                if (auto* linkParam = apvts.getRawParameterValue(pre + "OttXoverLink"))
                {
                    if (linkParam->load() >= 0.5f)
                    {
                        isSyncingXover.store(true, std::memory_order_relaxed);
                        if (auto* target = apvts.getParameter(pre + "Ott2LowMidXOver"))
                            target->setValueNotifyingHost(target->convertTo0to1(newValue));
                        isSyncingXover.store(false, std::memory_order_relaxed);
                    }
                }
            }
            else if (paramID.endsWith("Ott2LowMidXOver"))
            {
                juce::String pre = paramID.upToFirstOccurrenceOf("Ott2LowMidXOver", false, false);
                if (auto* linkParam = apvts.getRawParameterValue(pre + "OttXoverLink"))
                {
                    if (linkParam->load() >= 0.5f)
                    {
                        isSyncingXover.store(true, std::memory_order_relaxed);
                        if (auto* target = apvts.getParameter(pre + "OttLowMidXOver"))
                            target->setValueNotifyingHost(target->convertTo0to1(newValue));
                        isSyncingXover.store(false, std::memory_order_relaxed);
                    }
                }
            }
            else if (paramID.endsWith("OttMidHighXOver"))
            {
                juce::String pre = paramID.upToFirstOccurrenceOf("OttMidHighXOver", false, false);
                if (auto* linkParam = apvts.getRawParameterValue(pre + "OttXoverLink"))
                {
                    if (linkParam->load() >= 0.5f)
                    {
                        isSyncingXover.store(true, std::memory_order_relaxed);
                        if (auto* target = apvts.getParameter(pre + "Ott2MidHighXOver"))
                            target->setValueNotifyingHost(target->convertTo0to1(newValue));
                        isSyncingXover.store(false, std::memory_order_relaxed);
                    }
                }
            }
            else if (paramID.endsWith("Ott2MidHighXOver"))
            {
                juce::String pre = paramID.upToFirstOccurrenceOf("Ott2MidHighXOver", false, false);
                if (auto* linkParam = apvts.getRawParameterValue(pre + "OttXoverLink"))
                {
                    if (linkParam->load() >= 0.5f)
                    {
                        isSyncingXover.store(true, std::memory_order_relaxed);
                        if (auto* target = apvts.getParameter(pre + "OttMidHighXOver"))
                            target->setValueNotifyingHost(target->convertTo0to1(newValue));
                        isSyncingXover.store(false, std::memory_order_relaxed);
                    }
                }
            }
            else if (paramID.endsWith("OttXoverLink"))
            {
                juce::String pre = paramID.upToFirstOccurrenceOf("OttXoverLink", false, false);
                if (newValue >= 0.5f)
                {
                    isSyncingXover.store(true, std::memory_order_relaxed);
                    if (auto* s1Low = apvts.getRawParameterValue(pre + "OttLowMidXOver"))
                        if (auto* t = apvts.getParameter(pre + "Ott2LowMidXOver"))
                            t->setValueNotifyingHost(t->convertTo0to1(s1Low->load()));

                    if (auto* s1High = apvts.getRawParameterValue(pre + "OttMidHighXOver"))
                        if (auto* t = apvts.getParameter(pre + "Ott2MidHighXOver"))
                            t->setValueNotifyingHost(t->convertTo0to1(s1High->load()));
                    isSyncingXover.store(false, std::memory_order_relaxed);
                }
            }
        }

        offlineMixRenderer.triggerRender();
    }

    void AnatomyAudioProcessor::setFadeFromUI(int laneIndex, float inMs, float outMs, float inTension, float outTension, bool triggerRender) noexcept
    {
        if (laneIndex == 0)
        {
            fullMixFadeInMs.store(std::max(0.0f, inMs), std::memory_order_release);
            fullMixFadeOutMs.store(std::max(0.0f, outMs), std::memory_order_release);
            fullMixFadeInTension.store(juce::jlimit(-1.0f, 1.0f, inTension), std::memory_order_release);
            fullMixFadeOutTension.store(juce::jlimit(-1.0f, 1.0f, outTension), std::memory_order_release);
        }
        else if (laneIndex == 1)
        {
            customTransientReplacer.setFadeInMs(inMs);
            customTransientReplacer.setFadeOutMs(outMs);
            customTransientReplacer.setFadeInTension(inTension);
            customTransientReplacer.setFadeOutTension(outTension);
        }
        else if (laneIndex == 2)
        {
            customTonalReplacer.setFadeInMs(inMs);
            customTonalReplacer.setFadeOutMs(outMs);
            customTonalReplacer.setFadeInTension(inTension);
            customTonalReplacer.setFadeOutTension(outTension);
        }
        else if (laneIndex == 3)
        {
            customLayerReplacer.setFadeInMs(inMs);
            customLayerReplacer.setFadeOutMs(outMs);
            customLayerReplacer.setFadeInTension(inTension);
            customLayerReplacer.setFadeOutTension(outTension);
        }
        if (triggerRender)
            offlineMixRenderer.triggerRender();
    }

    void AnatomyAudioProcessor::getFadeForUI(int laneIndex, float& inMs, float& outMs, float& inTension, float& outTension) const noexcept
    {
        if (laneIndex == 0)
        {
            inMs = fullMixFadeInMs.load(std::memory_order_acquire);
            outMs = fullMixFadeOutMs.load(std::memory_order_acquire);
            inTension = fullMixFadeInTension.load(std::memory_order_acquire);
            outTension = fullMixFadeOutTension.load(std::memory_order_acquire);
        }
        else if (laneIndex == 1)
        {
            inMs = customTransientReplacer.getFadeInMs();
            outMs = customTransientReplacer.getFadeOutMs();
            inTension = customTransientReplacer.getFadeInTension();
            outTension = customTransientReplacer.getFadeOutTension();
        }
        else if (laneIndex == 2)
        {
            inMs = customTonalReplacer.getFadeInMs();
            outMs = customTonalReplacer.getFadeOutMs();
            inTension = customTonalReplacer.getFadeInTension();
            outTension = customTonalReplacer.getFadeOutTension();
        }
        else if (laneIndex == 3)
        {
            inMs = customLayerReplacer.getFadeInMs();
            outMs = customLayerReplacer.getFadeOutMs();
            inTension = customLayerReplacer.getFadeInTension();
            outTension = customLayerReplacer.getFadeOutTension();
        }
        else
        {
            inMs = 0.0f; outMs = 0.0f; inTension = 0.0f; outTension = 0.0f;
        }
    }

    void AnatomyAudioProcessor::setLaneSolo(int laneIndex, bool isSolo)
    {
        int current = getSoloMode();
        if (isSolo)
        {
            setSoloMode(laneIndex);
        }
        else
        {
            if (current == laneIndex) setSoloMode(0);
        }
    }

    bool AnatomyAudioProcessor::isLaneSolo(int laneIndex) const noexcept
    {
        return getSoloMode() == laneIndex;
    }

    void AnatomyAudioProcessor::storeCustomSampleFromUI(int laneIndex, const juce::AudioBuffer<float>& newBuffer, double sr) noexcept
    {
        {
            const juce::ScopedLock sl(lock);
            float durationMs = (sr > 0.0) ? (static_cast<float>(newBuffer.getNumSamples()) / static_cast<float>(sr)) * 1000.0f : 0.0f;

            if (laneIndex == 1)
            {
                customTransBuffer.makeCopyOf(newBuffer);
                customTransSampleRate = (sr > 0.0) ? sr : fileSampleRate;
                customTransientReplacer.loadSample(newBuffer, sr);
                transStartOffsetMs = 0.0f;
                transEndOffsetMs = durationMs;
                customTransientReplacer.setStartOffsetMs(0.0f);
                customTransientReplacer.setEndOffsetMs(durationMs);
                invalidateLanePitchBakeLocked(1);
            }
            else if (laneIndex == 2)
            {
                customTonalBuffer.makeCopyOf(newBuffer);
                customTonalSampleRate = (sr > 0.0) ? sr : fileSampleRate;
                customTonalReplacer.loadSample(newBuffer, sr);
                tonalStartOffsetMs = 0.0f;
                tonalEndOffsetMs = durationMs;
                customTonalReplacer.setStartOffsetMs(0.0f);
                customTonalReplacer.setEndOffsetMs(durationMs);
                invalidateLanePitchBakeLocked(2);
            }
            else if (laneIndex == 3)
            {
                customLayerBuffer.makeCopyOf(newBuffer);
                customLayerSampleRate = (sr > 0.0) ? sr : fileSampleRate;
                customLayerReplacer.loadSample(newBuffer, sr);
                layerStartOffsetMs = 0.0f;
                layerEndOffsetMs = durationMs;
                customLayerReplacer.setStartOffsetMs(0.0f);
                customLayerReplacer.setEndOffsetMs(durationMs);
                invalidateLanePitchBakeLocked(3);
            }
        }
        updateActiveSampleData();
        requestPitchBake(laneIndex, true);
        offlineMixRenderer.triggerRender();
    }

    void AnatomyAudioProcessor::clearCustomSampleFromUI(int laneIndex) noexcept
    {
        {
            const juce::ScopedLock sl(lock);
            if (laneIndex == 1)
            {
                customTransBuffer.setSize(0, 0);
                customTransientReplacer.clearSample();
                float origDurationMs = (fileSampleRate > 0.0) ? (static_cast<float>(transBufferThread.getNumSamples()) / static_cast<float>(fileSampleRate)) * 1000.0f : 0.0f;
                transStartOffsetMs = 0.0f;
                transEndOffsetMs = origDurationMs;
                customTransientReplacer.setStartOffsetMs(0.0f);
                customTransientReplacer.setEndOffsetMs(origDurationMs);
                invalidateLanePitchBakeLocked(1);
            }
            else if (laneIndex == 2)
            {
                customTonalBuffer.setSize(0, 0);
                customTonalReplacer.clearSample();
                float origDurationMs = (fileSampleRate > 0.0) ? (static_cast<float>(tonalBufferThread.getNumSamples()) / static_cast<float>(fileSampleRate)) * 1000.0f : 0.0f;
                tonalStartOffsetMs = 0.0f;
                tonalEndOffsetMs = origDurationMs;
                customTonalReplacer.setStartOffsetMs(0.0f);
                customTonalReplacer.setEndOffsetMs(origDurationMs);
                invalidateLanePitchBakeLocked(2);
            }
            else if (laneIndex == 3)
            {
                customLayerBuffer.setSize(0, 0);
                customLayerReplacer.clearSample();
                float origDurationMs = (fileSampleRate > 0.0) ? (static_cast<float>(transBufferThread.getNumSamples()) / static_cast<float>(fileSampleRate)) * 1000.0f : 0.0f;
                layerStartOffsetMs = 0.0f;
                layerEndOffsetMs = origDurationMs;
                customLayerReplacer.setStartOffsetMs(0.0f);
                customLayerReplacer.setEndOffsetMs(origDurationMs);
                invalidateLanePitchBakeLocked(3);
            }
        }

        updateActiveSampleData();
        requestPitchBake(laneIndex, true);
        offlineMixRenderer.triggerRender();
    }

    void AnatomyAudioProcessor::startSeparation(const juce::AudioBuffer<float>& inputAudio, double sourceSampleRate)
    {
        cleanUpGarbageBin();
        if (isThreadRunning()) stopThread(2000);
        {
            const juce::ScopedLock sl(lock);
            if (&rawInputBuffer != &inputAudio) rawInputBuffer.makeCopyOf(inputAudio);
            inputBufferThread.makeCopyOf(inputAudio);
            fileSampleRate = sourceSampleRate;
            customTransBuffer.setSize(0, 0);
            customTonalBuffer.setSize(0, 0);

            fullMixStartOffsetMs = 0.0f;
            fullMixEndOffsetMs = 0.0f;
            transStartOffsetMs = 0.0f;
            transEndOffsetMs = 0.0f;
            tonalStartOffsetMs = 0.0f;
            tonalEndOffsetMs = 0.0f;
            if (customLayerBuffer.getNumSamples() == 0)
            {
                layerStartOffsetMs = 0.0f;
                layerEndOffsetMs = 0.0f;
            }
        }
        needsReanalysis.store(true, std::memory_order_release);
    }

    void AnatomyAudioProcessor::handleAsyncReanalysis()
    {
        if (isAnalysisFinished.exchange(false, std::memory_order_acq_rel)) updateActiveSampleData();
        if (!isThreadRunning()) cleanUpGarbageBin();

        // Hybrid ノブ操作時の 120ms デバウンス（連続ドラッグ中の無駄な再計算を防止）
        if (hasDebouncedReanalysis.load(std::memory_order_acquire))
        {
            const juce::int64 elapsed = juce::Time::currentTimeMillis() - pendingReanalysisTimeMs.load(std::memory_order_relaxed);
            if (elapsed >= 120)
            {
                hasDebouncedReanalysis.store(false, std::memory_order_release);
                needsReanalysis.store(true, std::memory_order_release);
            }
        }

        if (!needsReanalysis.load(std::memory_order_acquire)) return;

        if (isThreadRunning()) signalThreadShouldExit();
        else
        {
            const juce::ScopedLock sl(lock);
            if (rawInputBuffer.getNumSamples() > 0)
            {
                inputBufferThread.makeCopyOf(rawInputBuffer);
                needsReanalysis.store(false, std::memory_order_release);
                startThread();
            }
            else needsReanalysis.store(false, std::memory_order_release);
        }
    }

    void AnatomyAudioProcessor::run()
    {
        juce::AudioBuffer<float> localTrans, localTonal;
        const SeparationParams params = buildCurrentSeparationParams();

        separator.prepare(fileSampleRate);
        separator.performSeparation(inputBufferThread, localTrans, localTonal, params, this);
        if (threadShouldExit()) return;

        {
            const juce::ScopedLock sl(lock);
            lastSeparatedMode = params.mode;
            lastSeparatedModeAtomic.store(static_cast<int>(params.mode), std::memory_order_release);
            transBufferThread.makeCopyOf(localTrans);
            tonalBufferThread.makeCopyOf(localTonal);
            transBufferUI.makeCopyOf(localTrans);
            tonalBufferUI.makeCopyOf(localTonal);

            double durationMs = (static_cast<double>(transBufferThread.getNumSamples()) / fileSampleRate) * 1000.0;

            fullMixStartOffsetMs = 0.0f;
            fullMixEndOffsetMs = static_cast<float>(durationMs);
            if (customTransBuffer.getNumSamples() == 0)
            {
                transStartOffsetMs = 0.0f;
                transEndOffsetMs = static_cast<float>(durationMs);
                invalidateLanePitchBakeLocked(1);
            }
            if (customTonalBuffer.getNumSamples() == 0)
            {
                tonalStartOffsetMs = 0.0f;
                tonalEndOffsetMs = static_cast<float>(durationMs);
                invalidateLanePitchBakeLocked(2);
            }
            if (customLayerBuffer.getNumSamples() == 0)
            {
                layerStartOffsetMs = 0.0f;
                layerEndOffsetMs = static_cast<float>(durationMs);
                customLayerReplacer.setStartOffsetMs(0.0f);
                customLayerReplacer.setEndOffsetMs(static_cast<float>(durationMs));
            }
        }
        isAnalysisFinished.store(true, std::memory_order_release);
        separationGeneration.fetch_add(1, std::memory_order_release);
        requestPitchBake(1, true);
        requestPitchBake(2, true);

        offlineMixRenderer.triggerRender();
    }

    void AnatomyAudioProcessor::clearAllSamples()
    {
        // 1. バックグラウンド分離スレッドを安全停止
        needsReanalysis.store(false, std::memory_order_release);
        hasDebouncedReanalysis.store(false, std::memory_order_release);
        isAnalysisFinished.store(false, std::memory_order_release);
        if (isThreadRunning())
        {
            signalThreadShouldExit();
            stopThread(2000);
        }

        // 2. オーディオスレッド向けのスナップショットを空にしてボイス停止要求
        auditionPlayer.stop();
        pendingClearVoices.store(true, std::memory_order_release);
        SharedSampleData* oldData = masterSampleData.exchange(nullptr, std::memory_order_acq_rel);
        if (oldData != nullptr)
            garbageBin.push_back(oldData);
        canonicalLoopRefSamples.store(0, std::memory_order_release);

        // 3. 全レーンのオーディオバッファ・オフセット・フェード・ファイル履歴をクリア
        {
            const juce::ScopedLock sl(lock);
            rawInputBuffer.setSize(0, 0);
            inputBufferThread.setSize(0, 0);
            transBufferThread.setSize(0, 0);
            tonalBufferThread.setSize(0, 0);
            transBufferUI.setSize(0, 0);
            tonalBufferUI.setSize(0, 0);
            customTransBuffer.setSize(0, 0);
            customTonalBuffer.setSize(0, 0);
            customLayerBuffer.setSize(0, 0);

            customTransientReplacer.clearSample();
            customTonalReplacer.clearSample();
            customLayerReplacer.clearSample();

            pendingPitchBakeMask.store(0u, std::memory_order_release);
            cancelPitchBakeMask.store(0x7u, std::memory_order_release);
            pitchBakeFinished.store(false, std::memory_order_release);
            invalidateLanePitchBakeLocked(1);
            invalidateLanePitchBakeLocked(2);
            invalidateLanePitchBakeLocked(3);

            for (int i = 0; i < 4; ++i)
            {
                lastLoadedFiles[i] = juce::File();
                customSampleNames[i] = {};
            }

            fullMixStartOffsetMs.store(0.0f, std::memory_order_release);
            fullMixEndOffsetMs.store(0.0f, std::memory_order_release);
            fullMixFadeInMs.store(0.0f, std::memory_order_release);
            fullMixFadeOutMs.store(0.0f, std::memory_order_release);
            fullMixFadeInTension.store(0.0f, std::memory_order_release);
            fullMixFadeOutTension.store(0.0f, std::memory_order_release);
            transStartOffsetMs.store(0.0f, std::memory_order_release);
            transEndOffsetMs.store(0.0f, std::memory_order_release);
            tonalStartOffsetMs.store(0.0f, std::memory_order_release);
            tonalEndOffsetMs.store(0.0f, std::memory_order_release);
            layerStartOffsetMs.store(0.0f, std::memory_order_release);
            layerEndOffsetMs.store(0.0f, std::memory_order_release);

            customTransientReplacer.setStartOffsetMs(0.0f);
            customTransientReplacer.setEndOffsetMs(0.0f);
            customTransientReplacer.setFade(0.0f, 0.0f, 0.0f, 0.0f);

            customTonalReplacer.setStartOffsetMs(0.0f);
            customTonalReplacer.setEndOffsetMs(0.0f);
            customTonalReplacer.setFadeInMs(0.0f);
            customTonalReplacer.setFadeOutMs(0.0f);
            customTonalReplacer.setFadeInTension(0.0f);
            customTonalReplacer.setFadeOutTension(0.0f);

            customLayerReplacer.setStartOffsetMs(0.0f);
            customLayerReplacer.setEndOffsetMs(0.0f);
            customLayerReplacer.setFadeInMs(0.0f);
            customLayerReplacer.setFadeOutMs(0.0f);
            customLayerReplacer.setFadeInTension(0.0f);
            customLayerReplacer.setFadeOutTension(0.0f);
        }

        separator.resetProgress();
        separator.resetProfile();
        offlineMixRenderer.clearRenderedResults();
        separationGeneration.fetch_add(1, std::memory_order_release);
    }

    void AnatomyAudioProcessor::setSoloMode(int mode)
    {
        if (currentSoloMode.load(std::memory_order_acquire) != mode)
        {
            currentSoloMode.store(mode, std::memory_order_release);
            updateActiveSampleData();
            offlineMixRenderer.triggerRender();
        }
    }

    void AnatomyAudioProcessor::updateActiveSampleData()
    {
        juce::AudioBuffer<float> activeTrans, activeTonal, activeLayer;
        juce::AudioBuffer<float> origTrans, origTonal, rawSnap;
        bool hasCTrans = false, hasCTonal = false, hasCLayer = false;
        bool transBaked = false, tonalBaked = false, layerBaked = false;
        double baseSr = 44100.0, tSr = 44100.0, oSr = 44100.0, lSr = 44100.0;
        SeparationMode modeUsed = SeparationMode::Hybrid4D;

        const float transPitchSt = apvts.getRawParameterValue("transPitch")->load();
        const float tonalPitchSt = apvts.getRawParameterValue("tonalPitch")->load();
        const float layerPitchSt = apvts.getRawParameterValue("layerPitch")->load();
        const bool wantTransStretch = (getLanePitchMode(1) == PitchMode::Stretch) && (std::abs(transPitchSt) >= 0.01f);
        const bool wantTonalStretch = (getLanePitchMode(2) == PitchMode::Stretch) && (std::abs(tonalPitchSt) >= 0.01f);
        const bool wantLayerStretch = (getLanePitchMode(3) == PitchMode::Stretch) && (std::abs(layerPitchSt) >= 0.01f);

        {
            const juce::ScopedLock sl(lock);
            hasCTrans = (customTransBuffer.getNumSamples() > 0);
            hasCTonal = (customTonalBuffer.getNumSamples() > 0);
            hasCLayer = (customLayerBuffer.getNumSamples() > 0);

            const juce::AudioBuffer<float>& transSrc = hasCTrans ? customTransBuffer : transBufferThread;
            const juce::AudioBuffer<float>& tonalSrc = hasCTonal ? customTonalBuffer : tonalBufferThread;
            const juce::AudioBuffer<float>& layerSrc = customLayerBuffer;

            if (transSrc.getNumSamples() == 0 && tonalSrc.getNumSamples() == 0 && layerSrc.getNumSamples() == 0 && rawInputBuffer.getNumSamples() == 0)
                return;

            transBaked = wantTransStretch && pitchBakeStates[0].valid
                      && (pitchBakeStates[0].bakedSourceGen == pitchBakeStates[0].sourceGen)
                      && (pitchBakeStates[0].bakedBuffer.getNumSamples() > 0);
            tonalBaked = wantTonalStretch && pitchBakeStates[1].valid
                      && (pitchBakeStates[1].bakedSourceGen == pitchBakeStates[1].sourceGen)
                      && (pitchBakeStates[1].bakedBuffer.getNumSamples() > 0);
            layerBaked = wantLayerStretch && pitchBakeStates[2].valid
                      && (pitchBakeStates[2].bakedSourceGen == pitchBakeStates[2].sourceGen)
                      && (pitchBakeStates[2].bakedBuffer.getNumSamples() > 0);

            activeTrans.makeCopyOf(transBaked ? pitchBakeStates[0].bakedBuffer : transSrc);
            activeTonal.makeCopyOf(tonalBaked ? pitchBakeStates[1].bakedBuffer : tonalSrc);
            activeLayer.makeCopyOf(layerBaked ? pitchBakeStates[2].bakedBuffer : layerSrc);
            if (isLaneReversed(1)) LaneMixProcessor::reverseBufferInPlace(activeTrans);
            if (isLaneReversed(2)) LaneMixProcessor::reverseBufferInPlace(activeTonal);
            if (isLaneReversed(3)) LaneMixProcessor::reverseBufferInPlace(activeLayer);
            origTrans.makeCopyOf(transBufferThread);
            origTonal.makeCopyOf(tonalBufferThread);
            rawSnap.makeCopyOf(rawInputBuffer);

            baseSr   = (fileSampleRate > 0.0) ? fileSampleRate : 44100.0;
            tSr      = hasCTrans ? customTransSampleRate : baseSr;
            oSr      = hasCTonal ? customTonalSampleRate : baseSr;
            lSr      = hasCLayer ? customLayerSampleRate : baseSr;
            modeUsed = (rawInputBuffer.getNumSamples() > 0) ? lastSeparatedMode : getSeparationMode();
        }

        const int refSmp = std::max({ rawSnap.getNumSamples(), activeTrans.getNumSamples(), activeTonal.getNumSamples() });
        canonicalLoopRefSamples.store(refSmp, std::memory_order_release);

        SharedSampleData* newData = new SharedSampleData(
            std::move(activeTrans), std::move(activeTonal), std::move(activeLayer),
            std::move(origTrans), std::move(origTonal), std::move(rawSnap),
            hasCTrans, hasCTonal, hasCLayer,
            baseSr, tSr, oSr, lSr, modeUsed,
            transBaked, tonalBaked, layerBaked);

        SharedSampleData* oldData = masterSampleData.exchange(newData, std::memory_order_acq_rel);
        if (oldData != nullptr) garbageBin.push_back(oldData);
    }

    void AnatomyAudioProcessor::invalidateLanePitchBakeLocked(int laneIndex) noexcept
    {
        const int slot = laneIndex - 1;
        if (slot < 0 || slot >= 3) return;
        pitchBakeStates[slot].sourceGen++;
        pitchBakeStates[slot].valid = false;
        pitchBakeStates[slot].bakedBuffer.setSize(0, 0);
    }

    void AnatomyAudioProcessor::requestPitchBake(int laneIndex, bool immediate) noexcept
    {
        const int slot = laneIndex - 1;
        if (slot < 0 || slot >= 3) return;
        const uint32_t bit = (1u << static_cast<uint32_t>(slot));

        cancelPitchBakeMask.fetch_or(bit, std::memory_order_release);
        pendingPitchBakeMask.fetch_or(bit, std::memory_order_release);
        pitchBakeRequestTimeMs.store(juce::Time::currentTimeMillis(), std::memory_order_relaxed);
        if (immediate)
            pitchBakeImmediate.store(true, std::memory_order_release);
        pitchBakeWorker.notify();
    }

    void AnatomyAudioProcessor::runPitchBakeLoop(juce::Thread& worker)
    {
        while (!worker.threadShouldExit())
        {
            if (pendingPitchBakeMask.load(std::memory_order_acquire) == 0u)
            {
                worker.wait(200);
                continue;
            }

            if (!pitchBakeImmediate.load(std::memory_order_acquire))
            {
                const juce::int64 elapsed = juce::Time::currentTimeMillis()
                                          - pitchBakeRequestTimeMs.load(std::memory_order_relaxed);
                if (elapsed < 55)
                {
                    worker.wait(20);
                    continue;
                }
            }

            const uint32_t mask = pendingPitchBakeMask.exchange(0u, std::memory_order_acq_rel);
            pitchBakeImmediate.store(false, std::memory_order_release);
            if (mask == 0u) continue;

            pitchBakingActive.store(true, std::memory_order_release);

            for (int slot = 0; slot < 3 && !worker.threadShouldExit(); ++slot)
            {
                const uint32_t bit = (1u << static_cast<uint32_t>(slot));
                if ((mask & bit) == 0u) continue;

                const int laneIndex = slot + 1;
                cancelPitchBakeMask.fetch_and(~bit, std::memory_order_acq_rel);

                const char* pitchId = (slot == 0) ? "transPitch" : ((slot == 1) ? "tonalPitch" : "layerPitch");
                const float semitones = apvts.getRawParameterValue(pitchId)->load();
                const PitchMode mode = getLanePitchMode(laneIndex);

                juce::AudioBuffer<float> srcCopy;
                double sr = 44100.0;
                uint64_t srcGen = 0;
                bool alreadyUpToDate = false;
                bool needClear = false;

                {
                    const juce::ScopedLock sl(lock);
                    const auto& st = pitchBakeStates[slot];
                    srcGen = st.sourceGen;
                    sr = (fileSampleRate > 0.0) ? fileSampleRate : 44100.0;

                    if (mode != PitchMode::Stretch || std::abs(semitones) < 0.01f)
                    {
                        needClear = st.valid || (st.bakedBuffer.getNumSamples() > 0);
                        pitchBakeStates[slot].valid = false;
                        pitchBakeStates[slot].bakedBuffer.setSize(0, 0);
                    }
                    else if (st.valid && st.bakedSourceGen == srcGen && std::abs(st.bakedSemitones - semitones) < 0.005f)
                    {
                        alreadyUpToDate = true;
                    }
                    else
                    {
                        const juce::AudioBuffer<float>& srcRef = (slot == 0)
                            ? (customTransBuffer.getNumSamples() > 0 ? customTransBuffer : transBufferThread)
                            : ((slot == 1)
                                ? (customTonalBuffer.getNumSamples() > 0 ? customTonalBuffer : tonalBufferThread)
                                : customLayerBuffer);
                        if (srcRef.getNumSamples() > 0)
                            srcCopy.makeCopyOf(srcRef);
                    }
                }

                if (needClear)
                {
                    pitchBakeFinished.store(true, std::memory_order_release);
                    continue;
                }
                if (alreadyUpToDate || srcCopy.getNumSamples() == 0)
                    continue;

                juce::AudioBuffer<float> bakedOut;
                const bool ok = PitchShiftEngine::processStretchOffline(
                    srcCopy, sr, semitones, /*transientFastPreset=*/(slot == 0),
                    bakedOut, &worker, &cancelPitchBakeMask, bit);

                if (ok && !worker.threadShouldExit())
                {
                    const juce::ScopedLock sl(lock);
                    if (pitchBakeStates[slot].sourceGen == srcGen
                        && (cancelPitchBakeMask.load(std::memory_order_acquire) & bit) == 0u)
                    {
                        pitchBakeStates[slot].bakedBuffer = std::move(bakedOut);
                        pitchBakeStates[slot].bakedSourceGen = srcGen;
                        pitchBakeStates[slot].bakedSemitones = semitones;
                        pitchBakeStates[slot].valid = true;
                        pitchBakeFinished.store(true, std::memory_order_release);
                    }
                }
            }

            pitchBakingActive.store(false, std::memory_order_release);
        }
    }

    void AnatomyAudioProcessor::ensureSyncPitchBakeForExport()
    {
        bool anyUpdated = false;
        for (int slot = 0; slot < 3; ++slot)
        {
            const int laneIndex = slot + 1;
            const char* pitchId = (slot == 0) ? "transPitch" : ((slot == 1) ? "tonalPitch" : "layerPitch");
            const float semitones = apvts.getRawParameterValue(pitchId)->load();
            if (getLanePitchMode(laneIndex) != PitchMode::Stretch || std::abs(semitones) < 0.01f)
                continue;

            juce::AudioBuffer<float> srcCopy;
            double sr = 44100.0;
            uint64_t srcGen = 0;
            {
                const juce::ScopedLock sl(lock);
                const auto& st = pitchBakeStates[slot];
                srcGen = st.sourceGen;
                if (st.valid && st.bakedSourceGen == srcGen && std::abs(st.bakedSemitones - semitones) < 0.005f)
                    continue;
                sr = (fileSampleRate > 0.0) ? fileSampleRate : 44100.0;
                const juce::AudioBuffer<float>& srcRef = (slot == 0)
                    ? (customTransBuffer.getNumSamples() > 0 ? customTransBuffer : transBufferThread)
                    : ((slot == 1)
                        ? (customTonalBuffer.getNumSamples() > 0 ? customTonalBuffer : tonalBufferThread)
                        : customLayerBuffer);
                if (srcRef.getNumSamples() > 0)
                    srcCopy.makeCopyOf(srcRef);
            }

            if (srcCopy.getNumSamples() == 0)
                continue;

            juce::AudioBuffer<float> bakedOut;
            if (PitchShiftEngine::processStretchOffline(srcCopy, sr, semitones, (slot == 0), bakedOut, nullptr))
            {
                const juce::ScopedLock sl(lock);
                if (pitchBakeStates[slot].sourceGen == srcGen)
                {
                    pitchBakeStates[slot].bakedBuffer = std::move(bakedOut);
                    pitchBakeStates[slot].bakedSourceGen = srcGen;
                    pitchBakeStates[slot].bakedSemitones = semitones;
                    pitchBakeStates[slot].valid = true;
                    anyUpdated = true;
                }
            }
        }
        if (anyUpdated)
            updateActiveSampleData();
    }

void AnatomyAudioProcessor::cleanUpGarbageBin()
{
    auto it = garbageBin.begin();
    while (it != garbageBin.end())
    {
        SharedSampleData* oldData = *it;
        bool isStillReferencedByVoice = false;
        if (activeVoice.isActive && activeVoice.sampleData == oldData) isStillReferencedByVoice = true;
        for (int i = 0; i < maxReleasingVoices; ++i)
        {
            if (releasingVoices[i].isActive && releasingVoices[i].sampleData == oldData) isStillReferencedByVoice = true;
        }

        if (!isStillReferencedByVoice)
        {
            if (oldData != nullptr) delete oldData;
            it = garbageBin.erase(it);
        }
        else ++it;
    }
    for (auto* oldFxSnapshot : fxGarbageBin)
        if (oldFxSnapshot != nullptr) delete oldFxSnapshot;
    fxGarbageBin.clear();
}

void AnatomyAudioProcessor::flushPendingExports()
{
    for (int l = 0; l < 4; ++l)
    {
        if (exportLanes[l].state.load() != ExportRecordingCore::State::PendingWrite)
            continue;

        juce::File tempDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::tempDirectory);
        exportLanes[l].file = tempDir.getChildFile(
            "ANATOMY_Export_" + juce::String(juce::Random::getSystemRandom().nextInt64()) + ".wav");

        int finalLength = exportLanes[l].writePos;
        juce::AudioBuffer<float> trimmed(2, finalLength);
        for (int ch = 0; ch < 2; ++ch)
            trimmed.copyFrom(ch, 0, exportLanes[l].buffer, ch, 0, finalLength);

        juce::WavAudioFormat wavFormat;
        std::unique_ptr<juce::AudioFormatWriter> writer(wavFormat.createWriterFor(
            new juce::FileOutputStream(exportLanes[l].file),
            currentSampleRate, 2, 24, {}, 0));

        if (writer != nullptr)
        {
            writer->writeFromAudioSampleBuffer(trimmed, 0, finalLength);
            writer.reset();
            exportLanes[l].state.store(ExportRecordingCore::State::Ready);
        }
        else
        {
            exportLanes[l].state.store(ExportRecordingCore::State::Idle);
        }
    }
}

void AnatomyAudioProcessor::applyEffectsOffline(juce::AudioBuffer<float>& buffer, TargetRoute route, double sr)
{
    const std::vector<int>& order = getEffectOrder(route);
    if (order.empty()) return;

    int laneIdx = (route == TargetRoute::Transient) ? 0 : ((route == TargetRoute::Tonal) ? 1 : ((route == TargetRoute::FullMix) ? 2 : 3));
    const auto& c = cachedLanes[laneIdx];
    const int numSamples = buffer.getNumSamples();

    for (int idx : order)
    {
        if (idx == 0) // SAT
        {
            ADAA_Saturation sat;
            sat.prepare(sr, numSamples);
            if (c.satDrive) sat.setDrive(c.satDrive->load());
            if (c.satMix)   sat.setMix(c.satMix->load());
            if (c.satType)  sat.setType(static_cast<int>(c.satType->load()));
            if (c.satTrim)  sat.setOutputTrimDb(c.satTrim->load());
            if (c.satPre)   sat.setPreCutoffHz(c.satPre->load());
            sat.process(buffer);
        }
        else if (idx == 1) // BITCRUSH
        {
            BitCrusher bc;
            bc.prepare(sr, numSamples);
            if (c.bcBits)   bc.setBits(c.bcBits->load());
            if (c.bcDown)   bc.setDownsample(c.bcDown->load());
            if (c.bcMix)    bc.setMix(c.bcMix->load());
            if (c.bcJitter) bc.setJitter(c.bcJitter->load());
            bc.process(buffer);
        }
        else if (idx == 2) // NOISE
        {
            NoiseGenerator ns;
            ns.prepare(sr, numSamples);
            if (c.nsDecay)  ns.setDecay(c.nsDecay->load());
            if (c.nsMix)    ns.setMix(c.nsMix->load());
            if (c.nsType)   ns.setNoiseType(static_cast<int>(c.nsType->load()));
            if (c.nsGain)   ns.setGainDb(c.nsGain->load());
            if (c.nsAttack) ns.setAttack(c.nsAttack->load());
            if (c.nsBpFreq) ns.setBpCenterHz(c.nsBpFreq->load());
            ns.trigger();
            ns.process(buffer);
        }
        else if (idx == 3) // OTT
        {
            OTT_Multiband ott;
            ott.prepare(sr, numSamples);
            if (c.ottDepth) ott.setMix(c.ottDepth->load());
            if (c.ottTime)  ott.setTimeMultiplier(c.ottTime->load());
            if (c.ottLowMidXOver) ott.setLowMidXOver(c.ottLowMidXOver->load());
            if (c.ottMidHighXOver) ott.setMidHighXOver(c.ottMidHighXOver->load());
            if (c.ottGateFloor) ott.setGateFloorDb(c.ottGateFloor->load());
            if (c.ottPhaseMode) ott.setPhaseMode(static_cast<int>(c.ottPhaseMode->load()));
            if (c.ottXoverLink) ott.setXoverLink(c.ottXoverLink->load() >= 0.5f);
            for (int b = 0; b < 3; ++b)
            {
                if (c.ottBandUp[b])   ott.setBandUpward(b, c.ottBandUp[b]->load());
                if (c.ottBandDown[b]) ott.setBandDownward(b, c.ottBandDown[b]->load());
                if (c.ottBandGain[b]) ott.setBandGainDb(b, c.ottBandGain[b]->load());
            }

            // OTT Stage 2 (OTTx2 Dual Cascade)
            if (c.ott2On) ott.setStage2On(c.ott2On->load() >= 0.5f);
            if (c.ott2Depth) ott.setStage2Mix(c.ott2Depth->load());
            if (c.ott2Time) ott.setStage2TimeMultiplier(c.ott2Time->load());
            if (c.ott2LowMidXOver) ott.setStage2LowMidXOver(c.ott2LowMidXOver->load());
            if (c.ott2MidHighXOver) ott.setStage2MidHighXOver(c.ott2MidHighXOver->load());
            for (int b = 0; b < 3; ++b)
            {
                if (c.ott2BandUp[b])   ott.setStage2BandUpward(b, c.ott2BandUp[b]->load());
                if (c.ott2BandDown[b]) ott.setStage2BandDownward(b, c.ott2BandDown[b]->load());
                if (c.ott2BandGain[b]) ott.setStage2BandGainDb(b, c.ott2BandGain[b]->load());
            }

            ott.process(buffer);
        }
        else if (idx == 4) // GLUE
        {
            GlueCompressor glue;
            glue.prepare(sr, numSamples);
            if (c.glueDepth) glue.setMix(c.glueDepth->load());
            if (c.glueThr)   glue.setThresholdDb(c.glueThr->load());
            if (c.glueRatio) glue.setRatio(c.glueRatio->load());
            if (c.glueAtk)   glue.setAttackMs(c.glueAtk->load());
            if (c.glueRel)   glue.setReleaseMs(c.glueRel->load());
            if (c.glueMkp)   glue.setMakeupDb(c.glueMkp->load());
            glue.process(buffer);
        }
        else if (idx == 5) // LIMITER
        {
            Limiter lim;
            lim.prepare(sr, numSamples);
            if (c.limGain) lim.setInputGain(c.limGain->load());
            if (c.limCeil) lim.setCeiling(c.limCeil->load());
            if (c.limMix)  lim.setMix(c.limMix->load());
            if (c.limMode) lim.setMode(static_cast<int>(c.limMode->load()));
            lim.process(buffer);
        }
        else if (idx == 6) // TRANSIENT SHAPER
        {
            TransientShaper ts;
            ts.prepare(sr, numSamples);
            if (c.tsAttack)  ts.setAttack(c.tsAttack->load());
            if (c.tsSustain) ts.setSustain(c.tsSustain->load());
            if (c.tsMix)     ts.setMix(c.tsMix->load());
            ts.process(buffer);
        }
        else if (idx == 7) // AP_Filter (Kilohearts Disperser 型 ×1/×2/×4)
        {
            juce::ScopedNoDenormals noDenormals;
            AllPassFilter apf;
            apf.prepare(sr, numSamples);
            apf.setActive(true);
            if (c.apFreq)   apf.setFrequency(c.apFreq->load());
            if (c.apAmount) apf.setAmount(static_cast<int>(std::round(c.apAmount->load())));
            if (c.apPinch)  apf.setPinch(c.apPinch->load());
            if (c.apMode)   apf.setCascadeMode(static_cast<int>(std::round(c.apMode->load())));
            if (c.apGain)   apf.setOutputGainDb(c.apGain->load());
            if (c.apClip)   apf.setSafetyClip(c.apClip->load() >= 0.5f);
            if (c.apMix)    apf.setMix(c.apMix->load());
            apf.snapParametersToTarget(); // オフライン描画・書き出しでは平滑化ランプ無しで先頭から即ターゲット適用
            apf.process(buffer);
        }
    }
}

juce::File AnatomyAudioProcessor::createTemporaryWavForExport(int laneIndex)
{
    // Stretch モードで未ベイクのレーンがあれば最新ピッチで同期ベイクして EXPORT と試聴を完全一致させる
    ensureSyncPitchBakeForExport();

    // laneIndex: 0 = FullMix, 1 = Transient, 2 = Tonal
    double sr = (fileSampleRate > 0.0) ? fileSampleRate : 44100.0;

    juce::AudioBuffer<float> localTrans, localTonal, localLayer;
    {
        const juce::ScopedLock sl(lock);
        localTrans.makeCopyOf(customTransBuffer.getNumSamples() > 0 ? customTransBuffer : transBufferThread);
        localTonal.makeCopyOf(customTonalBuffer.getNumSamples() > 0 ? customTonalBuffer : tonalBufferThread);
        localLayer.makeCopyOf(customLayerBuffer);
    }

    auto resampledLen = [this](int baseLen, int lane, const char* pitchId) -> int {
        if (baseLen <= 0) return 0;
        if (getLanePitchMode(lane) == PitchMode::Stretch) return baseLen;
        const float st = apvts.getRawParameterValue(pitchId)->load();
        const float scale = std::pow(2.0f, st / 12.0f);
        return (scale < 1.0f) ? static_cast<int>(std::ceil(static_cast<double>(baseLen) / static_cast<double>(scale))) : baseLen;
    };

    int transSamples = resampledLen(localTrans.getNumSamples(), 1, "transPitch");
    int tonalSamples = resampledLen(localTonal.getNumSamples(), 2, "tonalPitch");
    int layerSamples = resampledLen(localLayer.getNumSamples(), 3, "layerPitch");
    int rawMaxSamples = std::max({transSamples, tonalSamples, layerSamples});
    if (rawMaxSamples == 0) return {};

    // エフェクトの余韻（Decay・AP_Filter 群遅延等）を含めるためにテイルを動的計算
    const double dynamicTailSec = std::clamp(std::max(1.5, getTailLengthSeconds()), 1.5, 10.0);
    int tailSamples = static_cast<int>(dynamicTailSec * sr);
    int maxSamples = rawMaxSamples + tailSamples;

    // 1. レンダリング用のバッファと VoiceState の準備
    juce::AudioBuffer<float> renderedTrans(2, maxSamples);
    juce::AudioBuffer<float> renderedTonal(2, maxSamples);
    juce::AudioBuffer<float> renderedLayer(2, maxSamples);
    renderedTrans.clear();
    renderedTonal.clear();
    renderedLayer.clear();

    VoiceState exportVoice;
    exportVoice.sampleData = masterSampleData.load(std::memory_order_relaxed); // atomic load
    exportVoice.clickReadIndex = 0.0;
    exportVoice.sustainReadIndex = 0.0;
    exportVoice.layerReadIndex = 0.0;
    
    // ピッチレシオ（generateVoiceSample は内部でこれを使う）
    exportVoice.pitchRatio = 1.0; 
    exportVoice.triggerVelocity = 1.0f;
    exportVoice.releaseGain = 1.0f;
    
    exportVoice.reallocateShifters(sr);

    float clickHold = apvts.getRawParameterValue("clickLength")->load();
    float clickCurve = apvts.getRawParameterValue("clickCurve")->load();
    
    float transPitch = apvts.getRawParameterValue("transPitch")->load();
    float tonalPitch = apvts.getRawParameterValue("tonalPitch")->load();
    float transScale = (std::abs(transPitch) >= 0.01f) ? std::pow(2.0f, transPitch / 12.0f) : 1.0f;
    float tonalScale = (std::abs(tonalPitch) >= 0.01f) ? std::pow(2.0f, tonalPitch / 12.0f) : 1.0f;
    
    // Tonal Offset の適用
    float tonalDelayMs = apvts.getRawParameterValue("tonalDelay")->load();
    exportVoice.sustainReadIndex = -(tonalDelayMs / 1000.0) * sr;

    // Layer Offset の適用
    float layerOffsetMs = apvts.getRawParameterValue("layerOffset")->load();
    exportVoice.layerReadIndex = -(layerOffsetMs / 1000.0) * sr;

    // Mix Gain の適用は generateVoiceSample 内には無いので後でかける
    float transMixGain = std::pow(10.0f, apvts.getRawParameterValue("transMixGain")->load() / 20.0f);
    float tonalMixGain = std::pow(10.0f, apvts.getRawParameterValue("tonalMixGain")->load() / 20.0f);
    float layerGain    = std::pow(10.0f, apvts.getRawParameterValue("layerGain")->load() / 20.0f);

    for (int s = 0; s < maxSamples; ++s)
    {
        float outTransL = 0.0f, outTransR = 0.0f, outTonalL = 0.0f, outTonalR = 0.0f, outLayerL = 0.0f, outLayerR = 0.0f;
        generateVoiceSample(exportVoice, outTransL, outTransR, outTonalL, outTonalR, outLayerL, outLayerR, clickHold, clickCurve, transScale, tonalScale, sr, /*soloOverride*/ 0);
        
        renderedTrans.setSample(0, s, outTransL * transMixGain);
        renderedTrans.setSample(1, s, outTransR * transMixGain);
        renderedTonal.setSample(0, s, outTonalL * tonalMixGain);
        renderedTonal.setSample(1, s, outTonalR * tonalMixGain);
        renderedLayer.setSample(0, s, outLayerL * layerGain);
        renderedLayer.setSample(1, s, outLayerR * layerGain);
    }

    // 2. 専用 FX 適用！
    applyEffectsOffline(renderedTrans, TargetRoute::Transient, sr);
    applyEffectsOffline(renderedTonal, TargetRoute::Tonal, sr);
    applyEffectsOffline(renderedLayer, TargetRoute::Layer, sr);

    // 3. 出力バッファ決定
    juce::AudioBuffer<float> exportBuf;

    if (laneIndex == 1) // Transient EXPORT
    {
        exportBuf.makeCopyOf(renderedTrans);
    }
    else if (laneIndex == 2) // Tonal EXPORT
    {
        exportBuf.makeCopyOf(renderedTonal);
    }
    else if (laneIndex == 3) // Layer EXPORT
    {
        exportBuf.makeCopyOf(renderedLayer);
    }
    else // FullMix EXPORT (laneIndex == 0)
    {
        int soloMode = getSoloMode();
        juce::AudioBuffer<float> fullMixBuf(2, maxSamples);
        fullMixBuf.clear();

        for (int s = 0; s < maxSamples; ++s)
        {
            float tL = (soloMode == 2 || soloMode == 3) ? 0.0f : renderedTrans.getSample(0, s);
            float tR = (soloMode == 2 || soloMode == 3) ? 0.0f : renderedTrans.getSample(1, s);
            float oL = (soloMode == 1 || soloMode == 3) ? 0.0f : renderedTonal.getSample(0, s);
            float oR = (soloMode == 1 || soloMode == 3) ? 0.0f : renderedTonal.getSample(1, s);
            float lL = (soloMode == 1 || soloMode == 2) ? 0.0f : renderedLayer.getSample(0, s);
            float lR = (soloMode == 1 || soloMode == 2) ? 0.0f : renderedLayer.getSample(1, s);

            fullMixBuf.setSample(0, s, tL + oL + lL);
            fullMixBuf.setSample(1, s, tR + oR + lR);
        }

        // FullMix 専用 FX 適用！
        applyEffectsOffline(fullMixBuf, TargetRoute::FullMix, sr);

        // FullMix の Start/End オフセットでトリミング (AP_Filter 動的テイル長も考慮)
        int fStartSmp = static_cast<int>((fullMixStartOffsetMs / 1000.0) * sr);
        int fEndSmp = (fullMixEndOffsetMs > 0.0f) ? (static_cast<int>((fullMixEndOffsetMs / 1000.0) * sr) + tailSamples) : maxSamples;

        fStartSmp = juce::jlimit(0, maxSamples, fStartSmp);
        fEndSmp = juce::jlimit(fStartSmp, maxSamples, fEndSmp);
        int trimLength = fEndSmp - fStartSmp;

        if (trimLength > 0 && trimLength < maxSamples)
        {
            exportBuf.setSize(2, trimLength);
            for (int ch = 0; ch < 2; ++ch)
                exportBuf.copyFrom(ch, 0, fullMixBuf, ch, fStartSmp, trimLength);
        }
        else
        {
            exportBuf.makeCopyOf(fullMixBuf);
        }
    }

    if (exportBuf.getNumSamples() == 0 || exportBuf.getNumChannels() == 0)
        return {};

    // 長い動的テイル確保時、末尾の完全無音区間 (-90 dBFS 以下) を安全トリムしてファイル肥大化を防止
    if (exportBuf.getNumSamples() > rawMaxSamples + static_cast<int>(0.25 * sr))
    {
        const int totalSmp = exportBuf.getNumSamples();
        const int minKeep = std::min(totalSmp, rawMaxSamples + static_cast<int>(0.25 * sr));
        int lastAudible = minKeep - 1;
        for (int s = totalSmp - 1; s >= minKeep; --s)
        {
            float peak = 0.0f;
            for (int ch = 0; ch < exportBuf.getNumChannels(); ++ch)
                peak = std::max(peak, std::abs(exportBuf.getSample(ch, s)));
            if (peak > 3.16e-5f) // -90 dBFS
            {
                lastAudible = std::min(totalSmp - 1, s + static_cast<int>(0.05 * sr));
                break;
            }
        }
        if (lastAudible + 1 < totalSmp)
            exportBuf.setSize(exportBuf.getNumChannels(), lastAudible + 1, true, false, false);
    }

    juce::File tempDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::tempDirectory);
    juce::String laneName = (laneIndex == 0 ? "FullMix" : (laneIndex == 1 ? "Transient" : (laneIndex == 2 ? "Tonal" : "Layer")));
    juce::File exportFile = tempDir.getChildFile("ANATOMY_" + laneName + "_" + juce::String(juce::Random::getSystemRandom().nextInt64()) + ".wav");

    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatWriter> writer(wavFormat.createWriterFor(
        new juce::FileOutputStream(exportFile),
        sr, exportBuf.getNumChannels(), 24, {}, 0));

    if (writer != nullptr)
    {
        writer->writeFromAudioSampleBuffer(exportBuf, 0, exportBuf.getNumSamples());
        writer.reset();
        return exportFile;
    }
    return {};
}

void OfflineMixRenderer::executeRender()
{
    if (threadShouldExit()) return;

    juce::AudioBuffer<float> localTrans, localTonal, localLayer;
    double sr = 44100.0;
    bool transBaked = false, tonalBaked = false, layerBaked = false;

    const float transPitch = processor.apvts.getRawParameterValue("transPitch")->load();
    const float tonalPitch = processor.apvts.getRawParameterValue("tonalPitch")->load();
    const float layerPitch = processor.apvts.getRawParameterValue("layerPitch")->load();
    const bool wantTransStretch = (processor.getLanePitchMode(1) == PitchMode::Stretch) && (std::abs(transPitch) >= 0.01f);
    const bool wantTonalStretch = (processor.getLanePitchMode(2) == PitchMode::Stretch) && (std::abs(tonalPitch) >= 0.01f);
    const bool wantLayerStretch = (processor.getLanePitchMode(3) == PitchMode::Stretch) && (std::abs(layerPitch) >= 0.01f);

    {
        const juce::ScopedLock sl(processor.lock);
        const auto& tSrc = processor.customTransBuffer.getNumSamples() > 0 ? processor.customTransBuffer : processor.transBufferThread;
        const auto& oSrc = processor.customTonalBuffer.getNumSamples() > 0 ? processor.customTonalBuffer : processor.tonalBufferThread;
        const auto& lSrc = processor.customLayerBuffer;

        transBaked = wantTransStretch && processor.pitchBakeStates[0].valid
                  && (processor.pitchBakeStates[0].bakedSourceGen == processor.pitchBakeStates[0].sourceGen)
                  && (processor.pitchBakeStates[0].bakedBuffer.getNumSamples() > 0);
        tonalBaked = wantTonalStretch && processor.pitchBakeStates[1].valid
                  && (processor.pitchBakeStates[1].bakedSourceGen == processor.pitchBakeStates[1].sourceGen)
                  && (processor.pitchBakeStates[1].bakedBuffer.getNumSamples() > 0);
        layerBaked = wantLayerStretch && processor.pitchBakeStates[2].valid
                  && (processor.pitchBakeStates[2].bakedSourceGen == processor.pitchBakeStates[2].sourceGen)
                  && (processor.pitchBakeStates[2].bakedBuffer.getNumSamples() > 0);

        localTrans.makeCopyOf(transBaked ? processor.pitchBakeStates[0].bakedBuffer : tSrc);
        localTonal.makeCopyOf(tonalBaked ? processor.pitchBakeStates[1].bakedBuffer : oSrc);
        localLayer.makeCopyOf(layerBaked ? processor.pitchBakeStates[2].bakedBuffer : lSrc);
        if (processor.isLaneReversed(1)) LaneMixProcessor::reverseBufferInPlace(localTrans);
        if (processor.isLaneReversed(2)) LaneMixProcessor::reverseBufferInPlace(localTonal);
        if (processor.isLaneReversed(3)) LaneMixProcessor::reverseBufferInPlace(localLayer);
        sr = processor.fileSampleRate;
    }

    const int transSamples = localTrans.getNumSamples();
    const int tonalSamples = localTonal.getNumSamples();
    const int layerSamples = localLayer.getNumSamples();
    const int maxSamples = std::max({transSamples, tonalSamples, layerSamples});
    if (maxSamples == 0) return;

    if (localTrans.getNumChannels() <= 0 && localTonal.getNumChannels() <= 0 && localLayer.getNumChannels() <= 0) return;

    juce::AudioBuffer<float> workTrans(2, maxSamples);
    juce::AudioBuffer<float> workTonal(2, maxSamples);
    juce::AudioBuffer<float> workLayer(2, maxSamples);
    workTrans.clear(); workTonal.clear(); workLayer.clear();

    if (transSamples > 0)
    {
        workTrans.copyFrom(0, 0, localTrans, 0, 0, transSamples);
        workTrans.copyFrom(1, 0, localTrans, localTrans.getNumChannels() > 1 ? 1 : 0, 0, transSamples);
    }
    if (tonalSamples > 0)
    {
        workTonal.copyFrom(0, 0, localTonal, 0, 0, tonalSamples);
        workTonal.copyFrom(1, 0, localTonal, localTonal.getNumChannels() > 1 ? 1 : 0, 0, tonalSamples);
    }
    if (layerSamples > 0)
    {
        workLayer.copyFrom(0, 0, localLayer, 0, 0, layerSamples);
        workLayer.copyFrom(1, 0, localLayer, localLayer.getNumChannels() > 1 ? 1 : 0, 0, layerSamples);
    }

    // Resample モードのレーンのみトリム開始位置基準で 4 点 Hermite リサンプリングを描画反映
    // (Stretch モードは Signalsmith Stretch ベイク済みバッファが既に入っているためそのまま表示)
    if (!transBaked && processor.getLanePitchMode(1) == PitchMode::Resample && transSamples > 0)
        PitchShiftEngine::applyResampleInPlace(workTrans, transPitch, static_cast<int>((processor.transStartOffsetMs / 1000.0) * sr));
    if (!tonalBaked && processor.getLanePitchMode(2) == PitchMode::Resample && tonalSamples > 0)
        PitchShiftEngine::applyResampleInPlace(workTonal, tonalPitch, static_cast<int>((processor.tonalStartOffsetMs / 1000.0) * sr));
    if (!layerBaked && processor.getLanePitchMode(3) == PitchMode::Resample && layerSamples > 0)
        PitchShiftEngine::applyResampleInPlace(workLayer, layerPitch, static_cast<int>((processor.layerStartOffsetMs / 1000.0) * sr));

    float transGain = std::pow(10.0f, processor.apvts.getRawParameterValue("transMixGain")->load() / 20.0f);
    float tonalGain = std::pow(10.0f, processor.apvts.getRawParameterValue("tonalMixGain")->load() / 20.0f);
    float layerGain = std::pow(10.0f, processor.apvts.getRawParameterValue("layerGain")->load() / 20.0f);
    
    float layerOffsetMs = processor.apvts.getRawParameterValue("layerOffset")->load();
    int layerOffsetSamples = static_cast<int>((layerOffsetMs / 1000.0f) * sr);

    juce::AudioBuffer<float> outputMix(2, maxSamples);
    juce::AudioBuffer<float> outTransRendered(2, maxSamples);
    juce::AudioBuffer<float> outTonalRendered(2, maxSamples);
    juce::AudioBuffer<float> outLayerRendered(2, maxSamples);
    outTransRendered.clear();
    outTonalRendered.clear();
    outLayerRendered.clear();
    std::vector<float> ratios(maxSamples * 2, 0.0f);

    float transStart = processor.transStartOffsetMs;
    float transEnd = processor.transEndOffsetMs;
    float tonalStart = processor.tonalStartOffsetMs;
    float tonalEnd = processor.tonalEndOffsetMs;
    float clickHold = processor.apvts.getRawParameterValue("clickLength")->load();

    int tStartSmp = static_cast<int>((transStart / 1000.0) * sr);
    int tEndSmp = (transEnd > 0.0f) ? static_cast<int>((transEnd / 1000.0) * sr) : transSamples;
    float sustainFade = processor.apvts.getRawParameterValue("clickCurve")->load();
    int tHoldSmp = static_cast<int>(((clickHold + sustainFade) / 1000.0) * sr);
    int oStartSmp = static_cast<int>((tonalStart / 1000.0) * sr);
    int oEndSmp = (tonalEnd > 0.0f) ? static_cast<int>((tonalEnd / 1000.0) * sr) : tonalSamples;

    float tonalDelayMs = processor.apvts.getRawParameterValue("tonalDelay")->load();
    int tonalOffsetSmp = static_cast<int>(-(tonalDelayMs / 1000.0) * sr);

    // フェード設定
    float tInMs, tOutMs, tInTension, tOutTension;
    processor.getFadeForUI(1, tInMs, tOutMs, tInTension, tOutTension);
    int tInSmp = static_cast<int>((tInMs / 1000.0) * sr);
    int tOutSmp = static_cast<int>((tOutMs / 1000.0) * sr);

    float oInMs, oOutMs, oInTension, oOutTension;
    processor.getFadeForUI(2, oInMs, oOutMs, oInTension, oOutTension);
    int oInSmp = static_cast<int>((oInMs / 1000.0) * sr);
    int oOutSmp = static_cast<int>((oOutMs / 1000.0) * sr);

    float lInMs, lOutMs, lInTension, lOutTension;
    processor.getFadeForUI(3, lInMs, lOutMs, lInTension, lOutTension);
    int lInSmp = static_cast<int>((lInMs / 1000.0) * sr);
    int lOutSmp = static_cast<int>((lOutMs / 1000.0) * sr);
    float lStart = processor.layerStartOffsetMs;
    float lEnd = processor.layerEndOffsetMs;
    int lStartSmp = static_cast<int>((lStart / 1000.0) * sr);
    int lEndSmp = (lEnd > 0.0f) ? static_cast<int>((lEnd / 1000.0) * sr) : layerSamples;

    int soloMode = processor.getSoloMode();
    float fStart = processor.fullMixStartOffsetMs;
    float fEnd = processor.fullMixEndOffsetMs;
    int fStartSmp = static_cast<int>((fStart / 1000.0) * sr);
    int fEndSmp = (fEnd > 0.0f) ? static_cast<int>((fEnd / 1000.0) * sr) : maxSamples;

    const bool isTimeMode = (processor.lastSeparatedMode == SeparationMode::TimeDomain);

    float fmInMs = 0.0f, fmOutMs = 0.0f, fmInTension = 0.0f, fmOutTension = 0.0f;
    processor.getFadeForUI(0, fmInMs, fmOutMs, fmInTension, fmOutTension);
    const int fmInSmp  = static_cast<int>((fmInMs / 1000.0) * sr);
    const int fmOutSmp = static_cast<int>((fmOutMs / 1000.0) * sr);

    // 1. 個別レーン表示用バッファ (ネイティブ時間軸を維持: Start/End マーカーとの二重オフセットを完全防止!)
    juce::AudioBuffer<float> dispTrans(2, std::max(1, transSamples));
    juce::AudioBuffer<float> dispTonal(2, std::max(1, tonalSamples));
    juce::AudioBuffer<float> dispLayer(2, std::max(1, layerSamples));
    dispTrans.clear(); dispTonal.clear(); dispLayer.clear();
    if (transSamples > 0)
    {
        dispTrans.copyFrom(0, 0, workTrans, 0, 0, transSamples);
        dispTrans.copyFrom(1, 0, workTrans, 1, 0, transSamples);
        dispTrans.applyGain(transGain);
    }
    if (tonalSamples > 0)
    {
        dispTonal.copyFrom(0, 0, workTonal, 0, 0, tonalSamples);
        dispTonal.copyFrom(1, 0, workTonal, 1, 0, tonalSamples);
        dispTonal.applyGain(tonalGain);
    }
    if (layerSamples > 0)
    {
        dispLayer.copyFrom(0, 0, workLayer, 0, 0, layerSamples);
        dispLayer.copyFrom(1, 0, workLayer, 1, 0, layerSamples);
        dispLayer.applyGain(layerGain);
    }

    if (threadShouldExit()) return;
    if (transSamples > 0) processor.applyEffectsOffline(dispTrans, TargetRoute::Transient, sr);
    if (threadShouldExit()) return;
    if (tonalSamples > 0) processor.applyEffectsOffline(dispTonal, TargetRoute::Tonal, sr);
    if (threadShouldExit()) return;
    if (layerSamples > 0) processor.applyEffectsOffline(dispLayer, TargetRoute::Layer, sr);

    // Phase 2: レーン別 HPF / LPF / M/S Width / Pan / Phase Invert をオフライン波形にも反映
    {
        LaneMixProcessor offMix;
        offMix.prepare(sr > 0.0 ? sr : 44100.0, std::max(1, maxSamples));
        if (transSamples > 0)
            offMix.processInPlace(dispTrans, processor.getLaneMixParams(1), true);
        if (tonalSamples > 0)
        {
            offMix.reset();
            offMix.processInPlace(dispTonal, processor.getLaneMixParams(2), true);
        }
        if (layerSamples > 0)
        {
            offMix.reset();
            offMix.processInPlace(dispLayer, processor.getLaneMixParams(3), true);
        }
    }

    // 2. FullMix 合成用バッファ (Start/End トリム・Tonal/Layer Offset・フェードを実再生座標へ整列)
    for (int s = 0; s < maxSamples; ++s)
    {
        float tL = 0.0f, tR = 0.0f;
        float oL = 0.0f, oR = 0.0f;
        float lL = 0.0f, lR = 0.0f;

        const int exactClick   = tStartSmp + s;
        const int exactSustain = oStartSmp + s + tonalOffsetSmp;
        const int exactLayer   = lStartSmp + s - layerOffsetSamples;

        if ((!isTimeMode || s < tHoldSmp) && exactClick >= tStartSmp && exactClick < tEndSmp && exactClick < transSamples)
        {
            float fGain = 1.0f;
            if (tInSmp > 1 && s < tInSmp)
                fGain *= calculateFadeGain(static_cast<float>(s) / static_cast<float>(tInSmp), tInTension);
            const int remT = tEndSmp - exactClick;
            if (tOutSmp > 1 && remT < tOutSmp)
                fGain *= calculateFadeGain(static_cast<float>(remT) / static_cast<float>(tOutSmp), tOutTension);

            tL = dispTrans.getSample(0, exactClick) * fGain;
            tR = dispTrans.getSample(1, exactClick) * fGain;
        }

        if (exactSustain >= oStartSmp && exactSustain < oEndSmp && exactSustain < tonalSamples)
        {
            float fGain = 1.0f;
            const int relO = exactSustain - oStartSmp;
            if (oInSmp > 1 && relO < oInSmp)
                fGain *= calculateFadeGain(static_cast<float>(relO) / static_cast<float>(oInSmp), oInTension);
            const int remO = oEndSmp - exactSustain;
            if (oOutSmp > 1 && remO < oOutSmp)
                fGain *= calculateFadeGain(static_cast<float>(remO) / static_cast<float>(oOutSmp), oOutTension);

            oL = dispTonal.getSample(0, exactSustain) * fGain;
            oR = dispTonal.getSample(1, exactSustain) * fGain;
        }

        if (layerSamples > 0 && exactLayer >= lStartSmp && exactLayer < lEndSmp && exactLayer < layerSamples)
        {
            float fGain = 1.0f;
            const int relL = exactLayer - lStartSmp;
            if (lInSmp > 1 && relL >= 0 && relL < lInSmp)
                fGain *= calculateFadeGain(static_cast<float>(relL) / static_cast<float>(lInSmp), lInTension);
            const int remL = lEndSmp - exactLayer;
            if (lOutSmp > 1 && remL < lOutSmp)
                fGain *= calculateFadeGain(static_cast<float>(remL) / static_cast<float>(lOutSmp), lOutTension);

            lL = dispLayer.getSample(0, exactLayer) * fGain;
            lR = dispLayer.getSample(1, exactLayer) * fGain;
        }

        outTransRendered.setSample(0, s, tL);
        outTransRendered.setSample(1, s, tR);
        outTonalRendered.setSample(0, s, oL);
        outTonalRendered.setSample(1, s, oR);
        outLayerRendered.setSample(0, s, lL);
        outLayerRendered.setSample(1, s, lR);
    }

    // Phase 3: Transient トリガー Auto-Duck をオフライン合成へ反映 (pre-fader 基準に揃えて RT と一致)
    {
        const float scScale = (transGain > 0.001f) ? (1.0f / transGain) : 0.0f;
        AutoDuckFollower offDuck;
        offDuck.prepare(sr > 0.0 ? sr : 44100.0);
        offDuck.applySidechain(outTransRendered, outTonalRendered, outLayerRendered,
            processor.getTonalDuck(), processor.getTonalDuckRelMs(),
            processor.getLayerDuck(), processor.getLayerDuckRelMs(),
            scScale);
    }

    // 個別表示バッファへはネイティブ座標を保持したままコピー (空レーンはサイズ 0 を維持)
    if (transSamples > 0) std::swap(outTransRendered, dispTrans); else dispTrans.setSize(0, 0);
    if (tonalSamples > 0) std::swap(outTonalRendered, dispTonal); else dispTonal.setSize(0, 0);
    if (layerSamples > 0) std::swap(outLayerRendered, dispLayer); else dispLayer.setSize(0, 0);
    // 以降: disp* がミックス合成用 (シフト済), out*Rendered が各レーン表示用 (未シフト)
    auto& mixTrans = dispTrans;
    auto& mixTonal = dispTonal;
    auto& mixLayer = dispLayer;
    if (transSamples == 0) outTransRendered.setSize(0, 0);
    if (tonalSamples == 0) outTonalRendered.setSize(0, 0);
    if (layerSamples == 0) outLayerRendered.setSize(0, 0);

    const bool playTransOff = (soloMode == 0) ? !processor.isLaneMuted(1) : (soloMode == 1);
    const bool playTonalOff = (soloMode == 0) ? !processor.isLaneMuted(2) : (soloMode == 2);
    const bool playLayerOff = (soloMode == 0) ? !processor.isLaneMuted(3) : (soloMode == 3);

    for (int s = 0; s < maxSamples; ++s)
    {
        float tL = (!playTransOff || mixTrans.getNumSamples() == 0) ? 0.0f : mixTrans.getSample(0, s);
        float tR = (!playTransOff || mixTrans.getNumSamples() == 0) ? 0.0f : mixTrans.getSample(1, s);
        float oL = (!playTonalOff || mixTonal.getNumSamples() == 0) ? 0.0f : mixTonal.getSample(0, s);
        float oR = (!playTonalOff || mixTonal.getNumSamples() == 0) ? 0.0f : mixTonal.getSample(1, s);
        float lL = (!playLayerOff || mixLayer.getNumSamples() == 0) ? 0.0f : mixLayer.getSample(0, s);
        float lR = (!playLayerOff || mixLayer.getNumSamples() == 0) ? 0.0f : mixLayer.getSample(1, s);

        float mixL = tL + oL + lL;
        float mixR = tR + oR + lR;

        if (s < fStartSmp || s >= fEndSmp)
        {
            mixL = 0.0f;
            mixR = 0.0f;
        }
        else
        {
            float fmGain = 1.0f;
            const int relF = s - fStartSmp;
            const int remF = fEndSmp - s;
            if (fmInSmp > 1 && relF < fmInSmp)
                fmGain *= calculateFadeGain(static_cast<float>(relF) / static_cast<float>(fmInSmp), fmInTension);
            if (fmOutSmp > 1 && remF < fmOutSmp)
                fmGain *= calculateFadeGain(static_cast<float>(remF) / static_cast<float>(fmOutSmp), fmOutTension);
            mixL *= fmGain;
            mixR *= fmGain;
        }

        outputMix.setSample(0, s, mixL);
        outputMix.setSample(1, s, mixR);

        float tEnergy = (tL * tL) + (tR * tR);
        float oEnergy = (oL * oL) + (oR * oR);
        float lEnergy = (lL * lL) + (lR * lR);
        float sum = tEnergy + oEnergy + lEnergy;

        if (sum > 1.0e-6f)
        {
            ratios[s * 2]     = tEnergy / sum;
            ratios[s * 2 + 1] = lEnergy / sum;
        }
        else
        {
            ratios[s * 2]     = 0.5f;
            ratios[s * 2 + 1] = 0.0f;
        }
    }

    if (threadShouldExit()) return;
    processor.applyEffectsOffline(outputMix, TargetRoute::FullMix, sr);

    if (threadShouldExit()) return;
    {
        const juce::ScopedLock sl(renderLock);
        renderedFullMix.makeCopyOf(outputMix);
        renderedTransient.makeCopyOf(outTransRendered);
        renderedTonal.makeCopyOf(outTonalRendered);
        if (layerSamples > 0)
            renderedLayer.makeCopyOf(outLayerRendered);
        else
            renderedLayer.setSize(0, 0);
        componentRatios = std::move(ratios);
    }
    hasNewRender.store(true, std::memory_order_release);
}

juce::AudioProcessorEditor* AnatomyAudioProcessor::createEditor() { return new AnatomyAudioProcessorEditor(*this); }
bool AnatomyAudioProcessor::hasEditor() const { return true; }
const juce::String AnatomyAudioProcessor::getName() const { return "ANATOMY"; }
bool AnatomyAudioProcessor::acceptsMidi() const { return true; }
bool AnatomyAudioProcessor::producesMidi() const { return false; }
bool AnatomyAudioProcessor::isMidiEffect() const { return false; }
double AnatomyAudioProcessor::getTailLengthSeconds() const
{
    double maxTail = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        const auto& c = cachedLanes[i];
        if (c.apf != nullptr && c.apf->isActive() && c.apFreq != nullptr && c.apAmount != nullptr
            && c.apPinch != nullptr && c.apMode != nullptr && c.apMix != nullptr)
        {
            const float mix = c.apMix->load(std::memory_order_relaxed);
            if (mix <= 0.0001f) continue;
            const int base = static_cast<int>(std::round(c.apAmount->load(std::memory_order_relaxed)));
            const int mult = AllPassFilter::modeIndexToMultiplier(static_cast<int>(std::round(c.apMode->load(std::memory_order_relaxed))));
            const int stages = std::clamp(base * mult, 0, AllPassFilter::MaxStages);
            if (stages <= 0) continue;
            const double gd = AllPassFilter::computeMaxGroupDelaySec(
                stages,
                static_cast<double>(c.apFreq->load(std::memory_order_relaxed)),
                static_cast<double>(c.apPinch->load(std::memory_order_relaxed)));
            maxTail = std::max(maxTail, std::min(20.0, gd * 2.5));
        }
    }
    return maxTail;
}
int AnatomyAudioProcessor::getNumPrograms() { return 1; }
int AnatomyAudioProcessor::getCurrentProgram() { return 0; }
void AnatomyAudioProcessor::setCurrentProgram(int) {}
const juce::String AnatomyAudioProcessor::getProgramName(int) { return {}; }
void AnatomyAudioProcessor::changeProgramName(int, const juce::String&) {}

// ── バイナリシリアライズ・ヘルパー ────────────────────────────────
// AudioBuffer を MemoryOutputStream に書き出す: [channels:int32][samples:int32][float data...]
static void writeBufferToStream(juce::MemoryOutputStream& out, const juce::AudioBuffer<float>& buf)
{
    int ch = buf.getNumChannels();
    int ns = buf.getNumSamples();
    out.writeInt(ch);
    out.writeInt(ns);
    for (int c = 0; c < ch; ++c)
        out.write(buf.getReadPointer(c), sizeof(float) * static_cast<size_t>(ns));
}

// MemoryInputStream から AudioBuffer を読み出す
static juce::AudioBuffer<float> readBufferFromStream(juce::MemoryInputStream& in)
{
    int ch = in.readInt();
    int ns = in.readInt();
    if (ch <= 0 || ch > 2 || ns <= 0 || ns > 48000 * 60 * 5) // 安全制限: 最大5分
        return {};

    juce::AudioBuffer<float> buf(ch, ns);
    for (int c = 0; c < ch; ++c)
        in.read(buf.getWritePointer(c), sizeof(float) * static_cast<size_t>(ns));
    return buf;
}

void AnatomyAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::MemoryOutputStream out(destData, false);

    // 1. APVTS パラメータ状態を XML → バイナリブロックとして先頭に格納
    juce::MemoryBlock apvtsBlock;
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary(*xml, apvtsBlock);

    out.writeInt(static_cast<int>(apvtsBlock.getSize()));
    out.write(apvtsBlock.getData(), apvtsBlock.getSize());

    // 2. マジックナンバーでオーディオデータセクション開始を明示 (ANA2 = Version 6: SlotLayout + Lock状態)
    out.writeInt(0x414E4132); // "ANA2"
    out.writeInt(6);          // Version: 6

    // 3. fileSampleRate
    out.writeDouble(fileSampleRate);

    // 4. メインの入力バッファ（分離前のオリジナル音声）
    {
        const juce::ScopedLock sl(lock);
        writeBufferToStream(out, inputBufferThread);
    }

    // 5. カスタム差し替えバッファ（存在する場合のみ）
    bool hasCustomTrans = (customTransBuffer.getNumSamples() > 0);
    bool hasCustomTonal = (customTonalBuffer.getNumSamples() > 0);
    bool hasCustomLayer = (customLayerBuffer.getNumSamples() > 0);
    out.writeBool(hasCustomTrans);
    if (hasCustomTrans) {
        writeBufferToStream(out, customTransBuffer);
        out.writeString(customSampleNames[1]);
    }
    out.writeBool(hasCustomTonal);
    if (hasCustomTonal) {
        writeBufferToStream(out, customTonalBuffer);
        out.writeString(customSampleNames[2]);
    }
    out.writeBool(hasCustomLayer);
    if (hasCustomLayer) {
        writeBufferToStream(out, customLayerBuffer);
        out.writeString(customSampleNames[3]);
    }

    // 6. START/END オフセット
    out.writeFloat(transStartOffsetMs);
    out.writeFloat(transEndOffsetMs);
    out.writeFloat(tonalStartOffsetMs);
    out.writeFloat(tonalEndOffsetMs);
    out.writeFloat(layerStartOffsetMs);
    out.writeFloat(layerEndOffsetMs);

    // 7. フェード情報
    out.writeFloat(customTransientReplacer.getFadeInMs());
    out.writeFloat(customTransientReplacer.getFadeOutMs());
    out.writeFloat(customTransientReplacer.getFadeInTension());
    out.writeFloat(customTransientReplacer.getFadeOutTension());

    out.writeFloat(customTonalReplacer.getFadeInMs());
    out.writeFloat(customTonalReplacer.getFadeOutMs());
    out.writeFloat(customTonalReplacer.getFadeInTension());
    out.writeFloat(customTonalReplacer.getFadeOutTension());

    out.writeFloat(customLayerReplacer.getFadeInMs());
    out.writeFloat(customLayerReplacer.getFadeOutMs());
    out.writeFloat(customLayerReplacer.getFadeInTension());
    out.writeFloat(customLayerReplacer.getFadeOutTension());

    // 8. Solo モード
    out.writeInt(currentSoloMode.load(std::memory_order_acquire));

    // 9. エフェクト処理順 & バイパス（isActive）状態（ChipBar復元用）
    auto writeOrderAndActive = [&](const std::vector<int>& order, const std::unique_ptr<AudioEffect> pool[kNumEffects])
    {
        out.writeInt(static_cast<int>(order.size()));
        for (int idx : order) out.writeInt(idx);
        for (int i = 0; i < kNumEffects; ++i)
        {
            bool active = (pool[i] != nullptr) ? pool[i]->isActive() : true;
            out.writeBool(active);
        }
    };
    writeOrderAndActive(transEffectOrder, transientPool);
    writeOrderAndActive(tonalEffectOrder, tonalPool);
    writeOrderAndActive(layerEffectOrder, layerPool);
    writeOrderAndActive(fullMixEffectOrder, fullMixPool);

    // 10. 直近ロードファイルパス (4レーン)
    for (int i = 0; i < 4; ++i)
        out.writeString(lastLoadedFiles[i].getFullPathName());

    // 11. FullMix フェード情報 (Version 5+)
    out.writeFloat(fullMixFadeInMs.load(std::memory_order_acquire));
    out.writeFloat(fullMixFadeOutMs.load(std::memory_order_acquire));
    out.writeFloat(fullMixFadeInTension.load(std::memory_order_acquire));
    out.writeFloat(fullMixFadeOutTension.load(std::memory_order_acquire));

    // 12. スロット配置 (S01..S06) & レーン Lock 状態 (Version 6+)
    for (int r = 0; r < 4; ++r)
        for (int s = 0; s < 6; ++s)
            out.writeInt(laneSlotLayout[static_cast<size_t>(r)][static_cast<size_t>(s)]);
    for (int i = 0; i < 3; ++i)
        out.writeBool(laneLocked[i].load(std::memory_order_acquire));
}

void AnatomyAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    juce::MemoryInputStream in(data, static_cast<size_t>(sizeInBytes), false);

    // 1. APVTS ブロック読み出し
    int apvtsSize = in.readInt();
    if (apvtsSize > 0 && apvtsSize < sizeInBytes)
    {
        juce::MemoryBlock apvtsBlock(static_cast<size_t>(apvtsSize));
        in.read(apvtsBlock.getData(), static_cast<size_t>(apvtsSize));
        if (auto xmlState = getXmlFromBinary(apvtsBlock.getData(), static_cast<int>(apvtsBlock.getSize())))
            apvts.replaceState(juce::ValueTree::fromXml(*xmlState));
    }

    // 2. マジックナンバー確認（オーディオデータが無い旧セーブとの互換性）
    if (in.isExhausted()) return;
    int magic = in.readInt();
    int version = 1;
    if (magic == 0x414E4132) // "ANA2" (Version 2/3)
    {
        version = in.readInt();
    }
    else if (magic == 0x414E4154) // "ANAT" (Version 1)
    {
        version = 1;
    }
    else
    {
        return; // "ANAT" または "ANA2" でなければオーディオ無し
    }

    // V1.2.x 以前のセッション読み込み時は従来の TimeDomain モードで互換復元
    if (version < 3)
    {
        if (auto* sepParam = apvts.getParameter("sepMode"))
            sepParam->setValueNotifyingHost(0.0f);
    }

    // 3. fileSampleRate
    fileSampleRate = in.readDouble();
    if (fileSampleRate <= 0.0) fileSampleRate = 44100.0;

    // 4. メイン入力バッファ復元
    auto restoredInput = readBufferFromStream(in);

    // 5. カスタムバッファ復元
    juce::AudioBuffer<float> restoredCustomTrans, restoredCustomTonal, restoredCustomLayer;
    if (!in.isExhausted())
    {
        bool hasCustomTrans = in.readBool();
        if (hasCustomTrans) {
            restoredCustomTrans = readBufferFromStream(in);
            customSampleNames[1] = in.readString();
        }
    }
    if (!in.isExhausted())
    {
        bool hasCustomTonal = in.readBool();
        if (hasCustomTonal) {
            restoredCustomTonal = readBufferFromStream(in);
            customSampleNames[2] = in.readString();
        }
    }
    if (!in.isExhausted())
    {
        bool hasCustomLayer = in.readBool();
        if (hasCustomLayer) {
            restoredCustomLayer = readBufferFromStream(in);
            customSampleNames[3] = in.readString();
        }
    }

    // 6. START/END オフセット復元
    if (!in.isExhausted())
    {
        transStartOffsetMs = in.readFloat();
        transEndOffsetMs = in.readFloat();
        tonalStartOffsetMs = in.readFloat();
        tonalEndOffsetMs = in.readFloat();
    }
    if (!in.isExhausted())
    {
        layerStartOffsetMs = in.readFloat();
        layerEndOffsetMs = in.readFloat();
    }

    // 7. フェード復元
    if (!in.isExhausted())
    {
        float tIn = in.readFloat(), tOut = in.readFloat(), tInT = in.readFloat(), tOutT = in.readFloat();
        customTransientReplacer.setFadeInMs(tIn);
        customTransientReplacer.setFadeOutMs(tOut);
        customTransientReplacer.setFadeInTension(tInT);
        customTransientReplacer.setFadeOutTension(tOutT);
    }
    if (!in.isExhausted())
    {
        float oIn = in.readFloat(), oOut = in.readFloat(), oInT = in.readFloat(), oOutT = in.readFloat();
        customTonalReplacer.setFadeInMs(oIn);
        customTonalReplacer.setFadeOutMs(oOut);
        customTonalReplacer.setFadeInTension(oInT);
        customTonalReplacer.setFadeOutTension(oOutT);
    }
    if (!in.isExhausted())
    {
        float lIn = in.readFloat(), lOut = in.readFloat(), lInT = in.readFloat(), lOutT = in.readFloat();
        customLayerReplacer.setFadeInMs(lIn);
        customLayerReplacer.setFadeOutMs(lOut);
        customLayerReplacer.setFadeInTension(lInT);
        customLayerReplacer.setFadeOutTension(lOutT);
    }

    // 8. Solo モード復元
    if (!in.isExhausted())
    {
        currentSoloMode.store(in.readInt(), std::memory_order_release);
    }

    // 9. エフェクト処理順 & バイパス（isActive）状態の復元 (Version <= 3 は旧 7 FX 形式と後方互換)
    const int savedFxCount = (version >= 4) ? kNumEffects : 7;
    auto readOrderAndActive = [&](std::vector<int>& order, const std::unique_ptr<AudioEffect> pool[kNumEffects])
    {
        order.clear();
        if (in.isExhausted()) return;
        int count = in.readInt();
        if (count < 0 || count > kNumEffects) return;
        order.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count && !in.isExhausted(); ++i)
        {
            int idx = in.readInt();
            if (idx >= 0 && idx < kNumEffects)
                order.push_back(idx);
        }
        if (version >= 2)
        {
            for (int i = 0; i < savedFxCount && !in.isExhausted(); ++i)
            {
                bool active = in.readBool();
                if (pool[i] != nullptr)
                    pool[i]->setActive(active);
            }
            for (int i = savedFxCount; i < kNumEffects; ++i)
            {
                if (pool[i] != nullptr)
                    pool[i]->setActive(false);
            }
        }
    };
    if (!in.isExhausted())
    {
        readOrderAndActive(transEffectOrder, transientPool);
        readOrderAndActive(tonalEffectOrder, tonalPool);
        readOrderAndActive(layerEffectOrder, layerPool);
        readOrderAndActive(fullMixEffectOrder, fullMixPool);

        auto restoreChain = [this, version](TargetRoute route, const std::vector<int>& order)
        {
            for (int idx : order)
            {
                if (idx < 0 || idx >= kNumEffects) continue;
                AudioEffect* fx = nullptr;
                if (route == TargetRoute::Transient)     fx = transientPool[idx].get();
                else if (route == TargetRoute::Tonal)    fx = tonalPool[idx].get();
                else if (route == TargetRoute::Layer)    fx = layerPool[idx].get();
                else if (route == TargetRoute::FullMix)  fx = fullMixPool[idx].get();
                if (fx && version < 2) fx->setActive(true);
            }
            updateRouteOrder(route, order);
        };
        restoreChain(TargetRoute::Transient, transEffectOrder);
        restoreChain(TargetRoute::Tonal,     tonalEffectOrder);
        restoreChain(TargetRoute::Layer,     layerEffectOrder);
        restoreChain(TargetRoute::FullMix,   fullMixEffectOrder);

        // 10. 直近ロードファイルパス復元
        for (int i = 0; i < 4 && !in.isExhausted(); ++i)
        {
            auto path = in.readString();
            if (path.isNotEmpty())
                lastLoadedFiles[i] = juce::File(path);
        }

        // 11. FullMix フェード情報復元 (Version 5+)
        if (version >= 5 && !in.isExhausted())
        {
            const float fmIn = in.readFloat();
            const float fmOut = in.readFloat();
            const float fmInT = in.readFloat();
            const float fmOutT = in.readFloat();
            setFadeFromUI(0, fmIn, fmOut, fmInT, fmOutT, false);
        }
        else
        {
            setFadeFromUI(0, 0.0f, 0.0f, 0.0f, 0.0f, false);
        }

        // 12. スロット配置 & Lock 状態復元 (Version 6+; 旧バージョンは order を S01.. へ展開)
        if (version >= 6 && !in.isExhausted())
        {
            for (int r = 0; r < 4; ++r)
                for (int s = 0; s < 6 && !in.isExhausted(); ++s)
                    laneSlotLayout[static_cast<size_t>(r)][static_cast<size_t>(s)] = in.readInt();
            for (int i = 0; i < 3 && !in.isExhausted(); ++i)
                laneLocked[i].store(in.readBool(), std::memory_order_release);
        }
        else
        {
            const std::vector<int>* orders[4] = { &transEffectOrder, &tonalEffectOrder, &fullMixEffectOrder, &layerEffectOrder };
            for (int r = 0; r < 4; ++r)
            {
                laneSlotLayout[static_cast<size_t>(r)].fill(-1);
                for (size_t i = 0; i < orders[r]->size() && i < 6; ++i)
                    laneSlotLayout[static_cast<size_t>(r)][i] = (*orders[r])[i];
            }
            for (int i = 0; i < 3; ++i) laneLocked[i].store(false, std::memory_order_release);
        }

        stateLoadedFromHost.store(true, std::memory_order_release);
        fxLayoutRevision.fetch_add(1, std::memory_order_release);
    }

    // 10. バッファを設定し、分離・合成を再実行
    {
        const juce::ScopedLock sl(lock);
        if (restoredInput.getNumSamples() > 0)
        {
            inputBufferThread.makeCopyOf(restoredInput);
            rawInputBuffer.makeCopyOf(restoredInput);
        }
        if (restoredCustomTrans.getNumSamples() > 0)
        {
            customTransBuffer.makeCopyOf(restoredCustomTrans);
            customTransientReplacer.loadSample(restoredCustomTrans, fileSampleRate);
            customTransientReplacer.setStartOffsetMs(transStartOffsetMs);
            customTransientReplacer.setEndOffsetMs(transEndOffsetMs);
            invalidateLanePitchBakeLocked(1);
        }
        if (restoredCustomTonal.getNumSamples() > 0)
        {
            customTonalBuffer.makeCopyOf(restoredCustomTonal);
            customTonalReplacer.loadSample(restoredCustomTonal, fileSampleRate);
            customTonalReplacer.setStartOffsetMs(tonalStartOffsetMs);
            customTonalReplacer.setEndOffsetMs(tonalEndOffsetMs);
            invalidateLanePitchBakeLocked(2);
        }
        if (restoredCustomLayer.getNumSamples() > 0)
        {
            customLayerBuffer.makeCopyOf(restoredCustomLayer);
            customLayerReplacer.loadSample(restoredCustomLayer, fileSampleRate);
            customLayerReplacer.setStartOffsetMs(layerStartOffsetMs);
            customLayerReplacer.setEndOffsetMs(layerEndOffsetMs);
            invalidateLanePitchBakeLocked(3);
        }
    }

    if (restoredInput.getNumSamples() > 0)
    {
        // バックグラウンドスレッドで分離処理を再実行
        if (isThreadRunning())
        {
            signalThreadShouldExit();
            waitForThreadToExit(2000);
        }
        needsReanalysis.store(false, std::memory_order_release);
        startThread(juce::Thread::Priority::normal);
        requestPitchBake(1, true);
        requestPitchBake(2, true);
        requestPitchBake(3, true);
    }
    else
    {
        updateActiveSampleData();
        requestPitchBake(1, true);
        requestPitchBake(2, true);
        requestPitchBake(3, true);
        offlineMixRenderer.triggerRender();
    }
}

juce::File AnatomyAudioProcessor::getNeighborAudioFile(int laneIndex, bool isNext)
{
    if (laneIndex < 0 || laneIndex >= 4)
        return {};

    juce::File currentFile = lastLoadedFiles[laneIndex];
    if (!currentFile.existsAsFile() && laneIndex > 0)
    {
        currentFile = lastLoadedFiles[0];
    }
    if (!currentFile.existsAsFile())
        return {};

    auto parentDir = currentFile.getParentDirectory();
    if (!parentDir.isDirectory())
        return {};

    juce::Array<juce::File> files;
    {
        const juce::ScopedLock sl(dirScanLock);
        juce::int64 now = juce::Time::currentTimeMillis();
        if (lastScannedDir == parentDir && !cachedFolderFiles.isEmpty() && (now - lastScanTimeMs < 5000))
        {
            files = cachedFolderFiles;
        }
        else
        {
            auto rawFiles = parentDir.findChildFiles(juce::File::findFiles | juce::File::ignoreHiddenFiles,
                                                     false, "*.wav;*.aif;*.aiff;*.flac;*.mp3");
            files.ensureStorageAllocated(rawFiles.size());
            for (const auto& f : rawFiles)
            {
                if (!AudioFileLoader::isIgnoredSystemAudioFile(f) && f.getSize() > 0)
                    files.add(f);
            }
            std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b) {
                return a.getFileName().compareNatural(b.getFileName()) < 0;
            });
            cachedFolderFiles = files;
            lastScannedDir = parentDir;
            lastScanTimeMs = now;
        }
    }

    if (files.isEmpty())
        return {};

    int currentIndex = -1;
    for (int i = 0; i < files.size(); ++i)
    {
        if (files[i] == currentFile)
        {
            currentIndex = i;
            break;
        }
    }

    if (currentIndex == -1)
        return files.getFirst();

    if (files.size() == 1)
        return files.getFirst();

    int targetIndex = isNext ? (currentIndex + 1) : (currentIndex - 1);
    if (targetIndex >= files.size())
        targetIndex = 0;
    else if (targetIndex < 0)
        targetIndex = files.size() - 1;

    return files[targetIndex];
}

bool AnatomyAudioProcessor::loadCustomSampleFileFromUI(
    int laneIndex, const juce::File& file, juce::AudioFormatManager& fm,
    juce::AudioBuffer<float>& outBufferForWave, double& outSampleRate)
{
    if (laneIndex < 1 || laneIndex > 3 || !file.existsAsFile())
        return false;

    auto reader = AudioFileLoader::openReader(file, fm);
    if (reader == nullptr)
        return false;

    // 安全上限: 最大5分
    const double srcSr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
    const int maxAllowed = static_cast<int>(srcSr * 300.0);

    juce::AudioBuffer<float> rawBuf;
    if (!AudioFileLoader::readBufferSafe(*reader, rawBuf, maxAllowed, 2))
        return false;

    // メイン素材と異なるサンプルレートの場合は境界安全な Lagrange リサンプリングで整合
    double targetSr = fileSampleRate;
    {
        const juce::ScopedLock sl(lock);
        if (rawInputBuffer.getNumSamples() == 0 && fileSampleRate <= 0.0)
            fileSampleRate = srcSr;
        else if (rawInputBuffer.getNumSamples() == 0 && transBufferThread.getNumSamples() == 0
                 && customTransBuffer.getNumSamples() == 0 && customTonalBuffer.getNumSamples() == 0
                 && customLayerBuffer.getNumSamples() == 0)
            fileSampleRate = srcSr;
        targetSr = (fileSampleRate > 0.0) ? fileSampleRate : srcSr;
    }

    juce::AudioBuffer<float> finalBuf;
    if (std::abs(srcSr - targetSr) > 1.0)
    {
        AudioFileLoader::resampleSafe(rawBuf, srcSr, targetSr, finalBuf);
    }
    else
    {
        finalBuf = std::move(rawBuf);
    }

    storeCustomSampleFromUI(laneIndex, finalBuf, targetSr);
    setLastLoadedFile(laneIndex, file);
    setCustomSampleName(laneIndex, file.getFileNameWithoutExtension().substring(0, 8));

    outBufferForWave = std::move(finalBuf);
    outSampleRate = targetSr;
    return true;
}

juce::File AnatomyAudioProcessor::getRandomAudioFile(int laneIndex)
{
    if (laneIndex < 1 || laneIndex > 3)
        return {};

    juce::File currentFile = lastLoadedFiles[laneIndex];
    juce::File fallbackDir;
    if (currentFile.existsAsFile())
        fallbackDir = currentFile.getParentDirectory();
    else if (lastLoadedFiles[0].existsAsFile())
        fallbackDir = lastLoadedFiles[0].getParentDirectory();

    return sampleFolderManager.pickRandomFile(laneIndex, currentFile, fallbackDir);
}

juce::File AnatomyAudioProcessor::getPreviousRandomAudioFile(int laneIndex)
{
    if (laneIndex < 1 || laneIndex > 3)
        return {};
    return sampleFolderManager.popPreviousHistoryFile(laneIndex);
}

void AnatomyAudioProcessor::applyDefaultLimiterOnly()
{
    for (int r = 0; r < 4; ++r)
        laneSlotLayout[static_cast<size_t>(r)].fill(-1);
    laneSlotLayout[2][5] = 5; // FullMix S06 = Limiter

    for (int i = 0; i < kNumEffects; ++i)
    {
        if (transientPool[i]) transientPool[i]->setActive(false);
        if (tonalPool[i])     tonalPool[i]->setActive(false);
        if (layerPool[i])     layerPool[i]->setActive(false);
        if (fullMixPool[i])   fullMixPool[i]->setActive(i == 5);
    }

    updateRouteOrder(TargetRoute::Transient, {});
    updateRouteOrder(TargetRoute::Tonal,     {});
    updateRouteOrder(TargetRoute::Layer,     {});
    updateRouteOrder(TargetRoute::FullMix,   { 5 });
    fxLayoutRevision.fetch_add(1, std::memory_order_release);
}

void AnatomyAudioProcessor::captureABSnapshot(ABSnapshot& dst)
{
    dst.valid = true;
    dst.apvtsState = apvts.copyState();
    dst.effectOrders[0] = transEffectOrder;
    dst.effectOrders[1] = tonalEffectOrder;
    dst.effectOrders[2] = fullMixEffectOrder;
    dst.effectOrders[3] = layerEffectOrder;
    const std::unique_ptr<AudioEffect>* pools[4] = { transientPool, tonalPool, fullMixPool, layerPool };
    for (int r = 0; r < 4; ++r)
        for (int i = 0; i < kNumEffects; ++i)
            dst.effectActive[r][i] = (pools[r][i] != nullptr) ? pools[r][i]->isActive() : false;
    dst.slotLayout = laneSlotLayout;

    dst.startMs[0] = fullMixStartOffsetMs.load(std::memory_order_acquire);
    dst.endMs[0]   = fullMixEndOffsetMs.load(std::memory_order_acquire);
    dst.startMs[1] = transStartOffsetMs.load(std::memory_order_acquire);
    dst.endMs[1]   = transEndOffsetMs.load(std::memory_order_acquire);
    dst.startMs[2] = tonalStartOffsetMs.load(std::memory_order_acquire);
    dst.endMs[2]   = tonalEndOffsetMs.load(std::memory_order_acquire);
    dst.startMs[3] = layerStartOffsetMs.load(std::memory_order_acquire);
    dst.endMs[3]   = layerEndOffsetMs.load(std::memory_order_acquire);

    for (int l = 0; l < 4; ++l)
        getFadeForUI(l, dst.fadeInMs[l], dst.fadeOutMs[l], dst.fadeInTen[l], dst.fadeOutTen[l]);
    dst.soloMode = currentSoloMode.load(std::memory_order_acquire);
    for (int i = 0; i < 3; ++i)
        dst.locked[i] = laneLocked[i].load(std::memory_order_acquire);
    dst.lastSepMode = lastSeparatedModeAtomic.load(std::memory_order_acquire);

    auto copyBuf = [](juce::AudioBuffer<float>& dest, const juce::AudioBuffer<float>& src) {
        if (src.getNumSamples() > 0 && src.getNumChannels() > 0)
            dest.makeCopyOf(src);
        else
            dest.setSize(0, 0);
    };

    const juce::ScopedLock sl(lock);
    dst.fileSr        = fileSampleRate;
    dst.customTransSr = customTransSampleRate;
    dst.customTonalSr = customTonalSampleRate;
    dst.customLayerSr = customLayerSampleRate;
    for (int i = 0; i < 4; ++i)
    {
        dst.lastFiles[i]   = lastLoadedFiles[i];
        dst.customNames[i] = customSampleNames[i];
    }
    copyBuf(dst.rawBuf,         rawInputBuffer);
    copyBuf(dst.transBuf,       transBufferUI);
    copyBuf(dst.tonalBuf,       tonalBufferUI);
    copyBuf(dst.customTransBuf, customTransBuffer);
    copyBuf(dst.customTonalBuf, customTonalBuffer);
    copyBuf(dst.customLayerBuf, customLayerBuffer);
}

void AnatomyAudioProcessor::applyABSnapshot(const ABSnapshot& src)
{
    if (!src.valid) return;

    // 進行中のバックグラウンド分離を停止し、古いスレッド結果で上書きされる競合を防ぐ
    needsReanalysis.store(false, std::memory_order_release);
    hasDebouncedReanalysis.store(false, std::memory_order_release);
    isAnalysisFinished.store(false, std::memory_order_release);
    if (isThreadRunning())
    {
        signalThreadShouldExit();
        stopThread(2000);
    }

    auditionPlayer.stop();
    pendingClearVoices.store(true, std::memory_order_release);

    if (src.apvtsState.isValid())
        apvts.replaceState(src.apvtsState.createCopy());

    const std::unique_ptr<AudioEffect>* pools[4] = { transientPool, tonalPool, fullMixPool, layerPool };
    for (int r = 0; r < 4; ++r)
        for (int i = 0; i < kNumEffects; ++i)
            if (pools[r][i] != nullptr)
                pools[r][i]->setActive(src.effectActive[r][i]);

    laneSlotLayout = src.slotLayout;
    updateRouteOrder(TargetRoute::Transient, src.effectOrders[0]);
    updateRouteOrder(TargetRoute::Tonal,     src.effectOrders[1]);
    updateRouteOrder(TargetRoute::FullMix,   src.effectOrders[2]);
    updateRouteOrder(TargetRoute::Layer,     src.effectOrders[3]);

    // 全サンプルバッファとファイル履歴をロック下で復元
    auto copyBuf = [](juce::AudioBuffer<float>& dest, const juce::AudioBuffer<float>& from) {
        if (from.getNumSamples() > 0 && from.getNumChannels() > 0)
            dest.makeCopyOf(from);
        else
            dest.setSize(0, 0);
    };
    {
        const juce::ScopedLock sl(lock);
        fileSampleRate        = (src.fileSr > 0.0) ? src.fileSr : 44100.0;
        customTransSampleRate = (src.customTransSr > 0.0) ? src.customTransSr : 44100.0;
        customTonalSampleRate = (src.customTonalSr > 0.0) ? src.customTonalSr : 44100.0;
        customLayerSampleRate = (src.customLayerSr > 0.0) ? src.customLayerSr : 44100.0;
        for (int i = 0; i < 4; ++i)
        {
            lastLoadedFiles[i]   = src.lastFiles[i];
            customSampleNames[i] = src.customNames[i];
        }
        copyBuf(rawInputBuffer,    src.rawBuf);
        copyBuf(inputBufferThread, src.rawBuf);
        copyBuf(transBufferUI,     src.transBuf);
        copyBuf(transBufferThread, src.transBuf);
        copyBuf(tonalBufferUI,     src.tonalBuf);
        copyBuf(tonalBufferThread, src.tonalBuf);
        copyBuf(customTransBuffer, src.customTransBuf);
        copyBuf(customTonalBuffer, src.customTonalBuf);
        copyBuf(customLayerBuffer, src.customLayerBuf);

        pendingPitchBakeMask.store(0u, std::memory_order_release);
        cancelPitchBakeMask.store(0x7u, std::memory_order_release);
        pitchBakeFinished.store(false, std::memory_order_release);
        invalidateLanePitchBakeLocked(1);
        invalidateLanePitchBakeLocked(2);
        invalidateLanePitchBakeLocked(3);

        if (customTransBuffer.getNumSamples() > 0)
            customTransientReplacer.loadSample(customTransBuffer, customTransSampleRate);
        else
            customTransientReplacer.clearSample();

        if (customTonalBuffer.getNumSamples() > 0)
            customTonalReplacer.loadSample(customTonalBuffer, customTonalSampleRate);
        else
            customTonalReplacer.clearSample();

        if (customLayerBuffer.getNumSamples() > 0)
            customLayerReplacer.loadSample(customLayerBuffer, customLayerSampleRate);
        else
            customLayerReplacer.clearSample();
    }

    for (int l = 0; l < 4; ++l)
    {
        setOffsetsFromUI(l, src.startMs[l], src.endMs[l], false);
        setFadeFromUI(l, src.fadeInMs[l], src.fadeOutMs[l], src.fadeInTen[l], src.fadeOutTen[l], false);
    }
    currentSoloMode.store(src.soloMode, std::memory_order_release);
    for (int i = 0; i < 3; ++i)
        laneLocked[i].store(src.locked[i], std::memory_order_release);

    lastSeparatedMode = static_cast<SeparationMode>(src.lastSepMode);
    lastSeparatedModeAtomic.store(src.lastSepMode, std::memory_order_release);

    separationGeneration.fetch_add(1, std::memory_order_release);
    fxLayoutRevision.fetch_add(1, std::memory_order_release);
    synchronizePoolParameters();
    updateActiveSampleData();
    offlineMixRenderer.triggerRender();
}

void AnatomyAudioProcessor::initABSnapshotsIfNeeded()
{
    if (!abSnapshots[activeABSlot].valid)
        captureABSnapshot(abSnapshots[activeABSlot]);
}

void AnatomyAudioProcessor::switchABSlot(int targetSlot)
{
    const int target = juce::jlimit(0, 1, targetSlot);
    if (target == activeABSlot) return;

    // 現在のスロットに最新状態 (音源含む) を保存
    captureABSnapshot(abSnapshots[activeABSlot]);
    // 初回切替時のみ反対スロットが空なら現在の A を複製して開始し、以降の変更は完全独立
    if (!abSnapshots[target].valid)
    {
        captureABSnapshot(abSnapshots[target]);
        activeABSlot = target;
        return;
    }

    activeABSlot = target;
    applyABSnapshot(abSnapshots[activeABSlot]);
}

void AnatomyAudioProcessor::copyABSlot(int srcSlot, int dstSlot)
{
    const int s = juce::jlimit(0, 1, srcSlot);
    const int d = juce::jlimit(0, 1, dstSlot);
    captureABSnapshot(abSnapshots[activeABSlot]);
    if (!abSnapshots[s].valid) return;
    captureABSnapshot(abSnapshots[d]);
    if (s != activeABSlot)
    {
        // s から d へ全フィールド (バッファ含む) をコピー
        abSnapshots[d].valid = abSnapshots[s].valid;
        abSnapshots[d].apvtsState = abSnapshots[s].apvtsState.createCopy();
        for (int r = 0; r < 4; ++r) abSnapshots[d].effectOrders[r] = abSnapshots[s].effectOrders[r];
        std::memcpy(abSnapshots[d].effectActive, abSnapshots[s].effectActive, sizeof(abSnapshots[d].effectActive));
        abSnapshots[d].slotLayout = abSnapshots[s].slotLayout;
        std::memcpy(abSnapshots[d].startMs, abSnapshots[s].startMs, sizeof(abSnapshots[d].startMs));
        std::memcpy(abSnapshots[d].endMs, abSnapshots[s].endMs, sizeof(abSnapshots[d].endMs));
        std::memcpy(abSnapshots[d].fadeInMs, abSnapshots[s].fadeInMs, sizeof(abSnapshots[d].fadeInMs));
        std::memcpy(abSnapshots[d].fadeOutMs, abSnapshots[s].fadeOutMs, sizeof(abSnapshots[d].fadeOutMs));
        std::memcpy(abSnapshots[d].fadeInTen, abSnapshots[s].fadeInTen, sizeof(abSnapshots[d].fadeInTen));
        std::memcpy(abSnapshots[d].fadeOutTen, abSnapshots[s].fadeOutTen, sizeof(abSnapshots[d].fadeOutTen));
        abSnapshots[d].soloMode = abSnapshots[s].soloMode;
        std::memcpy(abSnapshots[d].locked, abSnapshots[s].locked, sizeof(abSnapshots[d].locked));
        abSnapshots[d].lastSepMode = abSnapshots[s].lastSepMode;
        abSnapshots[d].fileSr = abSnapshots[s].fileSr;
        abSnapshots[d].customTransSr = abSnapshots[s].customTransSr;
        abSnapshots[d].customTonalSr = abSnapshots[s].customTonalSr;
        abSnapshots[d].customLayerSr = abSnapshots[s].customLayerSr;
        for (int i = 0; i < 4; ++i)
        {
            abSnapshots[d].lastFiles[i] = abSnapshots[s].lastFiles[i];
            abSnapshots[d].customNames[i] = abSnapshots[s].customNames[i];
        }
        auto copyBuf = [](juce::AudioBuffer<float>& dest, const juce::AudioBuffer<float>& from) {
            if (from.getNumSamples() > 0 && from.getNumChannels() > 0) dest.makeCopyOf(from);
            else dest.setSize(0, 0);
        };
        copyBuf(abSnapshots[d].rawBuf,         abSnapshots[s].rawBuf);
        copyBuf(abSnapshots[d].transBuf,       abSnapshots[s].transBuf);
        copyBuf(abSnapshots[d].tonalBuf,       abSnapshots[s].tonalBuf);
        copyBuf(abSnapshots[d].customTransBuf, abSnapshots[s].customTransBuf);
        copyBuf(abSnapshots[d].customTonalBuf, abSnapshots[s].customTonalBuf);
        copyBuf(abSnapshots[d].customLayerBuf, abSnapshots[s].customLayerBuf);
        if (d == activeABSlot)
            applyABSnapshot(abSnapshots[activeABSlot]);
    }
}

bool AnatomyAudioProcessor::savePresetToFile(const juce::File& file, bool embedAudio)
{
    juce::MemoryBlock stateBlock;
    if (embedAudio)
    {
        getStateInformation(stateBlock);
    }
    else
    {
        juce::MemoryOutputStream out(stateBlock, false);
        juce::MemoryBlock apvtsBlock;
        if (auto xml = apvts.copyState().createXml())
            copyXmlToBinary(*xml, apvtsBlock);
        out.writeInt(static_cast<int>(apvtsBlock.getSize()));
        out.write(apvtsBlock.getData(), apvtsBlock.getSize());

        out.writeFloat(transStartOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(transEndOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(tonalStartOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(tonalEndOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(layerStartOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(layerEndOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(fullMixStartOffsetMs.load(std::memory_order_acquire));
        out.writeFloat(fullMixEndOffsetMs.load(std::memory_order_acquire));

        for (int l = 0; l < 4; ++l)
        {
            float fi = 0.0f, fo = 0.0f, fit = 0.0f, fot = 0.0f;
            getFadeForUI(l, fi, fo, fit, fot);
            out.writeFloat(fi); out.writeFloat(fo); out.writeFloat(fit); out.writeFloat(fot);
        }

        out.writeInt(currentSoloMode.load(std::memory_order_acquire));

        auto writeOrderAndActive = [&](const std::vector<int>& order, const std::unique_ptr<AudioEffect> pool[kNumEffects])
        {
            out.writeInt(static_cast<int>(order.size()));
            for (int idx : order) out.writeInt(idx);
            for (int i = 0; i < kNumEffects; ++i)
                out.writeBool(pool[i] != nullptr ? pool[i]->isActive() : false);
        };
        writeOrderAndActive(transEffectOrder, transientPool);
        writeOrderAndActive(tonalEffectOrder, tonalPool);
        writeOrderAndActive(layerEffectOrder, layerPool);
        writeOrderAndActive(fullMixEffectOrder, fullMixPool);

        for (int r = 0; r < 4; ++r)
            for (int s = 0; s < 6; ++s)
                out.writeInt(laneSlotLayout[static_cast<size_t>(r)][static_cast<size_t>(s)]);

        for (int i = 0; i < 4; ++i)
            out.writeString(lastLoadedFiles[i].getFullPathName());
        for (int i = 0; i < 3; ++i)
            out.writeBool(laneLocked[i].load(std::memory_order_acquire));
    }

    auto parent = file.getParentDirectory();
    if (!parent.exists()) parent.createDirectory();

    juce::TemporaryFile tmp(file);
    {
        juce::FileOutputStream fos(tmp.getFile());
        if (!fos.openedOk()) return false;
        fos.writeInt(0x414E5031); // "ANP1"
        fos.writeInt(1);          // Preset wrapper version 1
        fos.writeBool(embedAudio);
        fos.writeInt(static_cast<int>(stateBlock.getSize()));
        fos.write(stateBlock.getData(), stateBlock.getSize());
        fos.flush();
    }
    if (!tmp.overwriteTargetFileWithTemporary())
        return false;

    currentPresetFile = file;
    return true;
}

bool AnatomyAudioProcessor::loadPresetFromFile(const juce::File& file, juce::AudioFormatManager& fm)
{
    if (!file.existsAsFile()) return false;
    juce::MemoryBlock raw;
    if (!file.loadFileAsData(raw) || raw.getSize() < 13) return false;

    juce::MemoryInputStream in(raw.getData(), raw.getSize(), false);
    if (in.readInt() != 0x414E5031) return false;
    const int ver = in.readInt();
    if (ver < 1) return false;
    const bool embedAudio = in.readBool();
    const int payloadSize = in.readInt();
    if (payloadSize <= 0 || payloadSize > static_cast<int>(raw.getSize())) return false;

    juce::MemoryBlock payload(static_cast<size_t>(payloadSize));
    in.read(payload.getData(), static_cast<size_t>(payloadSize));

    if (embedAudio)
    {
        setStateInformation(payload.getData(), static_cast<int>(payload.getSize()));
        currentPresetFile = file;
        return true;
    }

    // 軽量モード: パラメータ＋FX＋オフセット＋フェードを復元し、参照ファイルが存在すれば安全ロード
    juce::MemoryInputStream pin(payload.getData(), payload.getSize(), false);
    const int apvtsSize = pin.readInt();
    if (apvtsSize > 0 && apvtsSize < payloadSize)
    {
        juce::MemoryBlock ab(static_cast<size_t>(apvtsSize));
        pin.read(ab.getData(), static_cast<size_t>(apvtsSize));
        if (auto xml = getXmlFromBinary(ab.getData(), static_cast<int>(ab.getSize())))
            apvts.replaceState(juce::ValueTree::fromXml(*xml));
    }

    if (!pin.isExhausted())
    {
        const float ts = pin.readFloat(), te = pin.readFloat();
        const float os = pin.readFloat(), oe = pin.readFloat();
        const float ls = pin.readFloat(), le = pin.readFloat();
        const float fs = pin.readFloat(), fe = pin.readFloat();
        setOffsetsFromUI(1, ts, te, false);
        setOffsetsFromUI(2, os, oe, false);
        setOffsetsFromUI(3, ls, le, false);
        setOffsetsFromUI(0, fs, fe, false);
    }
    for (int l = 0; l < 4 && !pin.isExhausted(); ++l)
    {
        const float fi = pin.readFloat(), fo = pin.readFloat(), fit = pin.readFloat(), fot = pin.readFloat();
        setFadeFromUI(l, fi, fo, fit, fot, false);
    }
    if (!pin.isExhausted())
        currentSoloMode.store(pin.readInt(), std::memory_order_release);

    auto readOrderAndActive = [&](std::vector<int>& order, const std::unique_ptr<AudioEffect> pool[kNumEffects])
    {
        order.clear();
        if (pin.isExhausted()) return;
        const int count = pin.readInt();
        if (count < 0 || count > kNumEffects) return;
        for (int i = 0; i < count && !pin.isExhausted(); ++i)
        {
            const int idx = pin.readInt();
            if (idx >= 0 && idx < kNumEffects) order.push_back(idx);
        }
        for (int i = 0; i < kNumEffects && !pin.isExhausted(); ++i)
        {
            const bool active = pin.readBool();
            if (pool[i] != nullptr) pool[i]->setActive(active);
        }
    };
    readOrderAndActive(transEffectOrder, transientPool);
    readOrderAndActive(tonalEffectOrder, tonalPool);
    readOrderAndActive(layerEffectOrder, layerPool);
    readOrderAndActive(fullMixEffectOrder, fullMixPool);

    for (int r = 0; r < 4; ++r)
        for (int s = 0; s < 6 && !pin.isExhausted(); ++s)
            laneSlotLayout[static_cast<size_t>(r)][static_cast<size_t>(s)] = pin.readInt();

    juce::String paths[4];
    for (int i = 0; i < 4 && !pin.isExhausted(); ++i)
        paths[i] = pin.readString();
    for (int i = 0; i < 3 && !pin.isExhausted(); ++i)
        laneLocked[i].store(pin.readBool(), std::memory_order_release);

    // 参照オーディオファイルが存在すれば読み込む (FullMix は非同期分離、他はカスタム読込)
    if (paths[0].isNotEmpty())
    {
        juce::File f0(paths[0]);
        if (f0.existsAsFile())
        {
            if (auto reader = AudioFileLoader::openReader(f0, fm))
            {
                const double sr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
                juce::AudioBuffer<float> buf;
                if (AudioFileLoader::readBufferSafe(*reader, buf, static_cast<int>(sr * 300.0), 2))
                {
                    startSeparation(buf, sr);
                    setLastLoadedFile(0, f0);
                }
            }
        }
    }
    for (int l = 1; l <= 3; ++l)
    {
        if (paths[l].isNotEmpty())
        {
            juce::File fl(paths[l]);
            if (fl.existsAsFile())
            {
                juce::AudioBuffer<float> wb;
                double wsr = 44100.0;
                loadCustomSampleFileFromUI(l, fl, fm, wb, wsr);
            }
            else
            {
                clearCustomSampleFromUI(l);
                setCustomSampleName(l, {});
            }
        }
        else
        {
            clearCustomSampleFromUI(l);
            setCustomSampleName(l, {});
        }
    }

    updateRouteOrder(TargetRoute::Transient, transEffectOrder);
    updateRouteOrder(TargetRoute::Tonal,     tonalEffectOrder);
    updateRouteOrder(TargetRoute::Layer,     layerEffectOrder);
    updateRouteOrder(TargetRoute::FullMix,   fullMixEffectOrder);

    fxLayoutRevision.fetch_add(1, std::memory_order_release);
    synchronizePoolParameters();
    updateActiveSampleData();
    offlineMixRenderer.triggerRender();
    currentPresetFile = file;
    return true;
}

bool AnatomyAudioProcessor::hasSamplerRootSource() const noexcept
{
    const juce::ScopedTryLock sl(lock);
    if (sl.isLocked())
    {
        const bool has = (customTonalBuffer.getNumSamples() >= 128)
                      || (rawInputBuffer.getNumSamples() >= 128)
                      || (tonalBufferUI.getNumSamples() >= 128);
        cachedHasRootSource.store(has, std::memory_order_relaxed);
    }
    return cachedHasRootSource.load(std::memory_order_relaxed);
}

bool AnatomyAudioProcessor::hasLayerMatchSource() const noexcept
{
    const juce::ScopedTryLock sl(lock);
    if (sl.isLocked())
    {
        const bool hasLayer = (customLayerBuffer.getNumSamples() >= 128);
        const bool hasRef   = (customTonalBuffer.getNumSamples() >= 128)
                           || (tonalBufferUI.getNumSamples() >= 128)
                           || (rawInputBuffer.getNumSamples() >= 128);
        cachedHasLayerMatchSource.store(hasLayer && hasRef, std::memory_order_relaxed);
    }
    return cachedHasLayerMatchSource.load(std::memory_order_relaxed);
}

PitchAnalyzer::AnalysisResult AnatomyAudioProcessor::analyzeSamplerRootNote(juce::String* outSourceTag) const
{
    juce::AudioBuffer<float> buf;
    double sr = 44100.0;
    juce::String fName;
    juce::String srcTag;
    {
        const juce::ScopedLock sl(lock);
        // Mutate 後に個別差し替えした Tonal にも追従するよう customTonalBuffer を最優先にする
        if (customTonalBuffer.getNumSamples() >= 128)
        {
            buf.makeCopyOf(customTonalBuffer);
            sr = customTonalSampleRate;
            fName = lastLoadedFiles[2].getFileName();
            srcTag = "TON";
        }
        else if (rawInputBuffer.getNumSamples() >= 128)
        {
            buf.makeCopyOf(rawInputBuffer);
            sr = fileSampleRate;
            fName = lastLoadedFiles[0].getFileName();
            srcTag = "RAW";
        }
        else if (tonalBufferUI.getNumSamples() >= 128)
        {
            buf.makeCopyOf(tonalBufferUI);
            sr = fileSampleRate;
            fName = lastLoadedFiles[0].getFileName();
            srcTag = "TON";
        }
    }
    if (outSourceTag != nullptr) *outSourceTag = srcTag;
    if (buf.getNumSamples() < 128) return {};
    return PitchAnalyzer::analyzeOmni(buf, sr, fName);
}

int AnatomyAudioProcessor::detectSamplerRootNote() const
{
    return analyzeSamplerRootNote().rootNote;
}

bool AnatomyAudioProcessor::matchLayerPitchToReference(float& outShiftSt, juce::String& outSummary)
{
    outShiftSt = 0.0f;
    outSummary.clear();

    juce::AudioBuffer<float> layerBuf, refBuf;
    double lSr = 44100.0, rSr = 44100.0;
    juce::String lName, rName;
    {
        const juce::ScopedLock sl(lock);
        if (customLayerBuffer.getNumSamples() < 128)
        {
            outSummary = "Load a Layer sample first";
            return false;
        }
        layerBuf.makeCopyOf(customLayerBuffer);
        lSr = customLayerSampleRate;
        lName = lastLoadedFiles[3].getFileName();

        if (customTonalBuffer.getNumSamples() >= 128)
        {
            refBuf.makeCopyOf(customTonalBuffer);
            rSr = customTonalSampleRate;
            rName = lastLoadedFiles[2].getFileName();
        }
        else if (tonalBufferUI.getNumSamples() >= 128)
        {
            refBuf.makeCopyOf(tonalBufferUI);
            rSr = fileSampleRate;
            rName = lastLoadedFiles[0].getFileName();
        }
        else if (rawInputBuffer.getNumSamples() >= 128)
        {
            refBuf.makeCopyOf(rawInputBuffer);
            rSr = fileSampleRate;
            rName = lastLoadedFiles[0].getFileName();
        }
    }

    if (refBuf.getNumSamples() < 128)
    {
        outSummary = "Load a Tonal or FullMix reference";
        return false;
    }

    const auto srcRes = PitchAnalyzer::analyzeOmni(layerBuf, lSr, lName);
    const auto refRes = PitchAnalyzer::analyzeOmni(refBuf, rSr, rName);
    if (srcRes.rootNote < 0 || refRes.rootNote < 0)
    {
        if (auto* p = apvts.getParameter("layerPitch"))
            p->setValueNotifyingHost(p->convertTo0to1(0.0f));
        outShiftSt = 0.0f;
        outSummary = "Pitch uncertain - reset Layer Pitch to 0.0 st";
        return false;
    }

    outShiftSt = PitchAnalyzer::computeShortestSemitoneShift(srcRes.rootNote, refRes.rootNote, srcRes.centsOffset, refRes.centsOffset);
    if (auto* p = apvts.getParameter("layerPitch"))
        p->setValueNotifyingHost(p->convertTo0to1(outShiftSt));

    outSummary = "Matched " + srcRes.detectedKeyStr + " -> " + refRes.detectedKeyStr
               + " (" + (outShiftSt >= 0.0f ? "+" : "") + juce::String(outShiftSt, 1) + " st)";
    return true;
}

bool AnatomyAudioProcessor::performMutate(juce::AudioFormatManager& fm,
                                          bool randPitch, bool randOffset, bool randFilter, bool randPanWidth)
{
    // Undo スナップショットを先に完全保存 (音源バッファ含む)
    captureABSnapshot(mutateUndoSnapshot);

    auto& rng = juce::Random::getSystemRandom();
    bool changed = false;

    const juce::String mixPre[3]   = { "trans", "tonal", "layer" };
    const juce::String pitchIds[3] = { "transPitch", "tonalPitch", "layerPitch" };

    for (int l = 1; l <= 3; ++l)
    {
        if (isLaneLocked(l)) continue;

        auto picked = getRandomAudioFile(l);
        if (picked.existsAsFile())
        {
            juce::AudioBuffer<float> wb;
            double wsr = 44100.0;
            if (loadCustomSampleFileFromUI(l, picked, fm, wb, wsr))
                changed = true;
        }

        const int idx = l - 1;
        if (randPitch)
        {
            if (auto* p = apvts.getParameter(pitchIds[idx]))
            {
                const float st = (rng.nextFloat() * 2.0f - 1.0f) * 4.0f;
                p->setValueNotifyingHost(p->convertTo0to1(st));
                changed = true;
            }
        }
        if (randOffset)
        {
            if (l == 2)
            {
                if (auto* p = apvts.getParameter("tonalDelay"))
                {
                    p->setValueNotifyingHost(p->convertTo0to1(rng.nextFloat() * 120.0f - 40.0f));
                    changed = true;
                }
            }
            else if (l == 3)
            {
                if (auto* p = apvts.getParameter("layerOffset"))
                {
                    p->setValueNotifyingHost(p->convertTo0to1(rng.nextFloat() * 60.0f));
                    changed = true;
                }
            }
        }
        if (randFilter)
        {
            if (auto* hp = apvts.getParameter(mixPre[idx] + "Hpf"))
                hp->setValueNotifyingHost(hp->convertTo0to1(rng.nextBool() ? (40.0f + rng.nextFloat() * 220.0f) : 20.0f));
            if (auto* lp = apvts.getParameter(mixPre[idx] + "Lpf"))
                lp->setValueNotifyingHost(lp->convertTo0to1(rng.nextBool() ? (2500.0f + rng.nextFloat() * 14000.0f) : 20000.0f));
            changed = true;
        }
        if (randPanWidth)
        {
            if (auto* pn = apvts.getParameter(mixPre[idx] + "Pan"))
                pn->setValueNotifyingHost(pn->convertTo0to1((rng.nextFloat() * 2.0f - 1.0f) * 0.45f));
            if (auto* wd = apvts.getParameter(mixPre[idx] + "Width"))
                wd->setValueNotifyingHost(wd->convertTo0to1(0.6f + rng.nextFloat() * 0.9f));
            changed = true;
        }
    }

    if (changed)
    {
        separationGeneration.fetch_add(1, std::memory_order_release);
        fxLayoutRevision.fetch_add(1, std::memory_order_release);
        updateActiveSampleData();
        offlineMixRenderer.triggerRender();
    }
    return changed;
}

bool AnatomyAudioProcessor::undoLastMutate()
{
    if (!mutateUndoSnapshot.valid) return false;
    applyABSnapshot(mutateUndoSnapshot);
    mutateUndoSnapshot.valid = false;
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AnatomyAudioProcessor(); }