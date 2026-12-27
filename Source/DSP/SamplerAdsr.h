// ==========================================
// File: SamplerAdsr.h
// RT-safe click-free curved ADSR envelope generator for ANATOMY Sampler Mode
// - PicoSampler / Wavetable 準拠:
//   * 最小 1.5ms raised-cosine アンチクリックアタック (ATK=0ms でもベース発音クリックゼロ)
//   * 8ms RC スムーザーによる鍵盤押下中 Sustain リアルタイム追従
//   * 自然な指数・カーブ可変 Release (末尾プチノイズ根絶)
// - Zero heap allocation, sample-accurate
// ==========================================
#pragma once

#include <cmath>
#include <algorithm>

class SamplerAdsr
{
public:
    enum class Stage { Idle, Attack, Decay, Sustain, Release };

    static constexpr float kMinAttackMs  = 1.5f;
    static constexpr float kMinReleaseMs = 2.0f;
    static constexpr float kPi           = 3.14159265358979323846f;

    void prepare(double sampleRate) noexcept
    {
        sr = (sampleRate > 0.0) ? sampleRate : 44100.0;
        // Wavetable AdsrEnvelope.h 準拠: Sustain ノブ追従時定数 約 8ms
        sustainFollowAlpha = 1.0f - std::exp(-1.0f / static_cast<float>(0.008 * sr));
        reset();
    }

    void reset() noexcept
    {
        stage = Stage::Idle;
        envLevel = 0.0f;
        phase = 0.0f;
        releaseStartLevel = 0.0f;
    }

    // Wavetable Phase 3 準拠: 旧ノート音声はボイス出力段の 3.5ms stealTail へ退避済みのため、
    // 新ノート自体は位相0・エンベロープ0から遅延ゼロ＆クリーンに立ち上げる
    void noteOn(float atkMs, float decMs, float susLevel, float relMs, float curve) noexcept
    {
        updateParams(atkMs, decMs, susLevel, relMs, curve);
        envLevel = 0.0f;
        phase = 0.0f;
        stage = Stage::Attack;
    }

    void noteOff() noexcept
    {
        if (stage == Stage::Idle || stage == Stage::Release)
            return;
        releaseStartLevel = envLevel;
        phase = 0.0f;
        if (releaseStartLevel <= 1.0e-5f)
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
        const float effAtkMs = std::max(kMinAttackMs, atkMs);
        const float effRelMs = std::max(kMinReleaseMs, relMs);
        attackSamples  = std::max(8.0f, effAtkMs * msToSmp);
        decaySamples   = std::max(8.0f, std::max(1.0f, decMs) * msToSmp);
        releaseSamples = std::max(8.0f, effRelMs * msToSmp);
        sustain        = std::clamp(susLevel, 0.0f, 1.0f);
        curveAmount    = std::clamp(curve, -1.0f, 1.0f);
        useAntiClickRamp = (atkMs < kMinAttackMs + 0.05f);
    }

    static float shapeCurve(float t01, float curve) noexcept
    {
        const float t = std::clamp(t01, 0.0f, 1.0f);
        if (std::abs(curve) < 1.0e-3f)
            return t;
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
                phase += 1.0f / attackSamples;
                if (phase >= 1.0f)
                {
                    envLevel = 1.0f;
                    phase = 0.0f;
                    stage = Stage::Decay;
                }
                else if (useAntiClickRamp)
                {
                    // raised-cosine 立ち上がり: 傾きが 0 から始まり 1 で丸く収まるためベースクリックゼロ
                    envLevel = 0.5f - 0.5f * std::cos(phase * kPi);
                }
                else
                {
                    // 先頭 1 サンプルの垂直ジャンプを防ぐため raised-cosine を極小区間ブレンド
                    const float base = shapeCurve(phase, curveAmount);
                    const float rc   = 0.5f - 0.5f * std::cos(std::min(1.0f, phase * 10.0f) * kPi);
                    envLevel = base * (phase < 0.1f ? rc : 1.0f);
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
                    const float shaped = shapeCurve(phase, curveAmount);
                    const float target = 1.0f + (sustain - 1.0f) * shaped;
                    envLevel = (target > sustain) ? target : (envLevel + sustainFollowAlpha * (sustain - envLevel));
                }
                return envLevel;
            }

            case Stage::Sustain:
                // 鍵盤押下中の Sustain 操作へ 8ms スムーザーで滑らかに追従
                envLevel += sustainFollowAlpha * (sustain - envLevel);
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
                    const float lin = 1.0f - shaped;
                    // 終盤の微小な傾きを raised-cosine でゼロへ収束させ、終了時のティックを完全に消す
                    const float tailFade = (phase > 0.90f)
                        ? (0.5f + 0.5f * std::cos(((phase - 0.90f) / 0.10f) * kPi))
                        : 1.0f;
                    envLevel = releaseStartLevel * lin * tailFade;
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
    float releaseStartLevel = 0.0f;
    float sustainFollowAlpha = 0.0028f;

    float attackSamples  = 66.15f;
    float decaySamples   = 11025.0f;
    float releaseSamples = 7938.0f;
    float sustain        = 1.0f;
    float curveAmount    = 0.0f;
    bool useAntiClickRamp = true;
};
