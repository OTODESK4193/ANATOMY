#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <atomic>
#include <cmath>

enum class SeparationMode : int
{
    TimeDomain = 0, // Classic cos^2 crossfade (time-domain only)
    Hybrid4D   = 1, // 4-axis (Time / Freq / Dynamics / Phase) multi-scale cascade
    Sampler    = 2  // Chromatic Sampler mode (Repitch / Stretch + curved ADSR)
};

struct SeparationParams
{
    SeparationMode mode = SeparationMode::TimeDomain;

    // Classic Time-Domain (cos^2 crossfade)
    float clickHoldMs   = 10.0f; // 0..50 ms
    float sustainFadeMs = 5.0f;  // 1..100 ms

    // Hybrid 4D Multi-Scale
    float splitBalance   = 0.0f;  // -1.0 (Tonal bias) .. +1.0 (Transient bias)
    float focusSharpness = 0.55f; // 0.0 (Soft) .. 1.0 (Surgical)
    float noiseBias      = 0.0f;  // -1.0 (Tonal) .. 0.0 (Auto) .. +1.0 (Transient)
    float tightness      = 0.50f; // 0.0 (Natural) .. 1.0 (Ultra-tight / strong de-ring)
};

struct SeparationProfile
{
    float oneShotScore    = 0.0f; // 0..1
    float polyphonicScore = 0.0f; // 0..1
    float pitchSweepScore = 0.0f; // 0..1
    bool  valid           = false;
};

/**
 * HpssSeparator (V1.3.0 Dual-Engine Edition)
 *
 * 1. TimeDomain Mode:
 *    従来のタイムドメイン cos^2 クロスフェード分離。
 *    trans + tonal === input を完全保証。
 *
 * 2. Hybrid4D Mode:
 *    時間軸・周波数・音量変化・位相/群遅延の4軸物理量 × 3スケールカスケード減算
 *    ＋ TKEO プリリンギング消去ゲート。最終段 tonal = input - trans で完全再構成を保証。
 */
class HpssSeparator
{
public:
    explicit HpssSeparator(int /*baseFftSize*/ = 2048) {}

    void prepare(double sampleRate)
    {
        currentSampleRate = (sampleRate > 0.0) ? sampleRate : 44100.0;
    }

    // V1.3.0 統合エントリポイント
    void performSeparation(const juce::AudioBuffer<float>& input,
                           juce::AudioBuffer<float>& trans,
                           juce::AudioBuffer<float>& tonal,
                           const SeparationParams& params,
                           juce::Thread* callingThread);

    // 後方互換オーバーロード (TimeDomain)
    void performSeparation(const juce::AudioBuffer<float>& input,
                           juce::AudioBuffer<float>& trans,
                           juce::AudioBuffer<float>& tonal,
                           float clickHoldMs,
                           float sustainFadeMs,
                           juce::Thread* callingThread)
    {
        SeparationParams p;
        p.mode = SeparationMode::TimeDomain;
        p.clickHoldMs = clickHoldMs;
        p.sustainFadeMs = sustainFadeMs;
        performSeparation(input, trans, tonal, p, callingThread);
    }

    float getProgress() const noexcept { return progress.load(std::memory_order_relaxed); }
    void resetProgress() noexcept { progress.store(0.0f, std::memory_order_relaxed); }
    void resetProfile() noexcept
    {
        profileOneShot.store(0.0f, std::memory_order_relaxed);
        profilePolyphonic.store(0.0f, std::memory_order_relaxed);
        profilePitchSweep.store(0.0f, std::memory_order_relaxed);
        profileValid.store(false, std::memory_order_release);
    }

    SeparationProfile getLastProfile() const noexcept
    {
        SeparationProfile out;
        out.oneShotScore    = profileOneShot.load(std::memory_order_relaxed);
        out.polyphonicScore = profilePolyphonic.load(std::memory_order_relaxed);
        out.pitchSweepScore = profilePitchSweep.load(std::memory_order_relaxed);
        out.valid           = profileValid.load(std::memory_order_acquire);
        return out;
    }

private:
    void performTimeDomainSeparation(const juce::AudioBuffer<float>& input,
                                     juce::AudioBuffer<float>& trans,
                                     juce::AudioBuffer<float>& tonal,
                                     float clickHoldMs,
                                     float sustainFadeMs,
                                     juce::Thread* callingThread);

    void performHybrid4DSeparation(const juce::AudioBuffer<float>& input,
                                   juce::AudioBuffer<float>& trans,
                                   juce::AudioBuffer<float>& tonal,
                                   const SeparationParams& params,
                                   juce::Thread* callingThread);

    double currentSampleRate = 44100.0;
    std::atomic<float> progress{ 0.0f };

    std::atomic<float> profileOneShot{ 0.0f };
    std::atomic<float> profilePolyphonic{ 0.0f };
    std::atomic<float> profilePitchSweep{ 0.0f };
    std::atomic<bool>  profileValid{ false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HpssSeparator)
};
