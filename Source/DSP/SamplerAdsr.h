// ==========================================
// File: SamplerAdsr.h
// RT-safe curved ADSR envelope generator for ANATOMY Sampler Mode
// - Zero heap allocation, sample-accurate
// - Adjustable curve (-1.0 Log/Concave .. 0.0 Linear .. +1.0 Exp/Convex)
// - Click-free retrigger from current level
// ==========================================
#pragma once

#include <cmath>
#include <algorithm>

class SamplerAdsr
{
public:
    enum class Stage { Idle, Attack, Decay, Sustain, Release };

    void prepare(double sampleRate) noexcept
    {
        sr = (sampleRate > 0.0) ? sampleRate : 44100.0;
        reset();
    }

    void reset() noexcept
    {
        stage = Stage::Idle;
        envLevel = 0.0f;
        phase = 0.0f;
        startLevel = 0.0f;
        releaseStartLevel = 0.0f;
    }

    void noteOn(float atkMs, float decMs, float susLevel, float relMs, float curve) noexcept
    {
        updateParams(atkMs, decMs, susLevel, relMs, curve);
        // Click-free retrigger: start attack from current level
        startLevel = envLevel;
        phase = 0.0f;
        if (attackSamples <= 1.0f)
        {
            envLevel = 1.0f;
            startLevel = 1.0f;
            stage = (decaySamples <= 1.0f) ? Stage::Sustain : Stage::Decay;
            if (stage == Stage::Sustain) envLevel = sustain;
        }
        else
        {
            stage = Stage::Attack;
        }
    }

    void noteOff() noexcept
    {
        if (stage == Stage::Idle || stage == Stage::Release)
            return;
        releaseStartLevel = envLevel;
        phase = 0.0f;
        if (releaseSamples <= 1.0f || releaseStartLevel <= 1.0e-5f)
        {
            envLevel = 0.0f;
            stage = Stage::Idle;
        }
        else
        {
            stage = Stage::Release;
        }
    }

    void updateParams(float atkMs, float decMs, float susLevel, float relMs, float curve) noexcept
    {
        const float msToSmp = static_cast<float>(sr * 0.001);
        attackSamples  = std::max(0.0f, atkMs * msToSmp);
        decaySamples   = std::max(1.0f, decMs * msToSmp);
        releaseSamples = std::max(1.0f, relMs * msToSmp);
        sustain        = std::clamp(susLevel, 0.0f, 1.0f);
        curveAmount    = std::clamp(curve, -1.0f, 1.0f);
    }

    static float shapeCurve(float t01, float curve) noexcept
    {
        const float t = std::clamp(t01, 0.0f, 1.0f);
        if (std::abs(curve) < 1.0e-3f)
            return t;
        // curve > 0 => fast rise / punchy drop (convex-out) or exponential feel
        // Map [-1..+1] smoothly to exponent in [0.25..4.0]
        const float expVal = std::pow(4.0f, -curve);
        return std::pow(t, expVal);
    }

    float processNextSample() noexcept
    {
        switch (stage)
        {
            case Stage::Idle:
                envLevel = 0.0f;
                return 0.0f;

            case Stage::Attack:
            {
                if (attackSamples <= 1.0f)
                {
                    envLevel = 1.0f;
                    stage = Stage::Decay;
                    phase = 0.0f;
                    return envLevel;
                }
                phase += 1.0f / attackSamples;
                if (phase >= 1.0f)
                {
                    envLevel = 1.0f;
                    phase = 0.0f;
                    stage = Stage::Decay;
                }
                else
                {
                    // Positive curve yields punchy fast attack rise (log-like)
                    const float shaped = shapeCurve(phase, curveAmount);
                    envLevel = startLevel + (1.0f - startLevel) * shaped;
                }
                return envLevel;
            }

            case Stage::Decay:
            {
                phase += 1.0f / decaySamples;
                if (phase >= 1.0f)
                {
                    envLevel = sustain;
                    stage = Stage::Sustain;
                }
                else
                {
                    // Positive curve yields snappy exponential decay drop
                    const float shaped = shapeCurve(phase, curveAmount);
                    envLevel = 1.0f + (sustain - 1.0f) * shaped;
                }
                return envLevel;
            }

            case Stage::Sustain:
                envLevel = sustain;
                return envLevel;

            case Stage::Release:
            {
                phase += 1.0f / releaseSamples;
                if (phase >= 1.0f)
                {
                    envLevel = 0.0f;
                    stage = Stage::Idle;
                }
                else
                {
                    const float shaped = shapeCurve(phase, curveAmount);
                    envLevel = releaseStartLevel * (1.0f - shaped);
                }
                return envLevel;
            }
        }
        return 0.0f;
    }

    bool isActive() const noexcept { return stage != Stage::Idle; }
    bool isReleasing() const noexcept { return stage == Stage::Release; }
    float getLevel() const noexcept { return envLevel; }
    Stage getStage() const noexcept { return stage; }

private:
    double sr = 44100.0;
    Stage stage = Stage::Idle;
    float envLevel = 0.0f;
    float phase = 0.0f;
    float startLevel = 0.0f;
    float releaseStartLevel = 0.0f;

    float attackSamples  = 88.2f;
    float decaySamples   = 11025.0f;
    float releaseSamples = 7938.0f;
    float sustain        = 1.0f;
    float curveAmount    = 0.0f;
};
