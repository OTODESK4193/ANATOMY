// ==========================================
// File: AutoDuckFollower.h
// ANATOMY Phase 3: Transient トリガー Auto-Duck サイドチェインエンベロープフォロワー
// - デュアルエンベロープ過渡検出 (fast peak vs slow baseline) により
//   アタック瞬間のみ自然に沈み、定常ブリードや残留ノイズで波形全体が縮まない設計
// - 95% 回復時間が D.REL (10..300ms) に一致する時定数 (tau = relMs / 3)
// - RT 安全・ゼロアロケーション・DUCK 0% 時完全バイパス
// ==========================================
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>
#include <algorithm>

class AutoDuckFollower
{
public:
    void prepare(double sampleRate) noexcept
    {
        sr = (sampleRate > 1.0) ? sampleRate : 44100.0;
        atkCoeff     = std::exp(-1.0f / static_cast<float>(0.0005 * sr)); // 0.5 ms fast attack
        slowAtkCoeff = std::exp(-1.0f / static_cast<float>(0.035  * sr)); // 35 ms baseline attack
        slowRelCoeff = std::exp(-1.0f / static_cast<float>(0.120  * sr)); // 120 ms baseline release
        reset();
    }

    void reset() noexcept
    {
        envTonal = 0.0f;
        envLayer = 0.0f;
        slowEnv  = 0.0f;
    }

    /**
     * transBuf のトランジェント過渡ピークから Tonal / Layer レーンへ個別リリースでダッキングを適用。
     * tonalDuck / layerDuck は 0.0 .. 1.0 (0.0 で完全バイパス)。
     * scScale は OfflineMixRenderer で post-gain 入力を pre-fader 基準に揃えるための係数。
     */
    void applySidechain(const juce::AudioBuffer<float>& transBuf,
                        juce::AudioBuffer<float>& tonalBuf,
                        juce::AudioBuffer<float>& layerBuf,
                        float tonalDuck, float tonalRelMs,
                        float layerDuck, float layerRelMs,
                        float scScale = 1.0f) noexcept
    {
        const bool doTonal = (tonalDuck > 1.0e-4f);
        const bool doLayer = (layerDuck > 1.0e-4f);
        if (!doTonal && !doLayer)
        {
            reset();
            return;
        }

        const int nSmp = transBuf.getNumSamples();
        const int tCh  = transBuf.getNumChannels();
        if (nSmp <= 0 || tCh <= 0) return;

        const float* scL = transBuf.getReadPointer(0);
        const float* scR = (tCh > 1) ? transBuf.getReadPointer(1) : scL;

        // D.REL (10..300ms) で 95% 回復するよう tau = relMs / 3.0 を採用
        const float relTauT = static_cast<float>(juce::jlimit(10.0f, 300.0f, tonalRelMs) * 0.001 / 3.0 * sr);
        const float relTauL = static_cast<float>(juce::jlimit(10.0f, 300.0f, layerRelMs) * 0.001 / 3.0 * sr);
        const float relT = std::exp(-1.0f / std::max(1.0f, relTauT));
        const float relL = std::exp(-1.0f / std::max(1.0f, relTauL));

        // フロア (-24 dBFS 相当) 未満の微細残留ノイズではダックさせず、
        // slowEnv ベースライン超過分 (= 実際のトランジェントアタック) に反応させる
        constexpr float kFloor      = 0.06f;
        constexpr float kSlowWeight = 0.70f;
        constexpr float kSens       = 1.85f;

        const int tonalLen = tonalBuf.getNumSamples();
        const int layerLen = layerBuf.getNumSamples();
        float* oL = (doTonal && tonalBuf.getNumChannels() > 0) ? tonalBuf.getWritePointer(0) : nullptr;
        float* oR = (doTonal && tonalBuf.getNumChannels() > 1) ? tonalBuf.getWritePointer(1) : nullptr;
        float* lL = (doLayer && layerBuf.getNumChannels() > 0) ? layerBuf.getWritePointer(0) : nullptr;
        float* lR = (doLayer && layerBuf.getNumChannels() > 1) ? layerBuf.getWritePointer(1) : nullptr;

        for (int i = 0; i < nSmp; ++i)
        {
            const float peak = std::max(std::abs(scL[i]), std::abs(scR[i])) * scScale;
            slowEnv = (peak > slowEnv)
                ? (slowAtkCoeff * slowEnv + (1.0f - slowAtkCoeff) * peak)
                : (slowRelCoeff * slowEnv + (1.0f - slowRelCoeff) * peak);

            const float excess = (peak - kFloor) - (slowEnv * kSlowWeight);
            const float det = std::min(1.0f, std::max(0.0f, excess * kSens));

            if (doTonal)
            {
                envTonal = (det > envTonal) ? (atkCoeff * envTonal + (1.0f - atkCoeff) * det)
                                            : (relT     * envTonal + (1.0f - relT)     * det);
                const float g = juce::jlimit(0.0f, 1.0f, 1.0f - envTonal * tonalDuck);
                if (i < tonalLen)
                {
                    if (oL != nullptr) oL[i] *= g;
                    if (oR != nullptr) oR[i] *= g;
                }
            }
            if (doLayer)
            {
                envLayer = (det > envLayer) ? (atkCoeff * envLayer + (1.0f - atkCoeff) * det)
                                            : (relL     * envLayer + (1.0f - relL)     * det);
                const float g = juce::jlimit(0.0f, 1.0f, 1.0f - envLayer * layerDuck);
                if (i < layerLen)
                {
                    if (lL != nullptr) lL[i] *= g;
                    if (lR != nullptr) lR[i] *= g;
                }
            }
        }
    }

private:
    double sr = 44100.0;
    float atkCoeff     = 0.95f;
    float slowAtkCoeff = 0.999f;
    float slowRelCoeff = 0.9998f;
    float envTonal = 0.0f;
    float envLayer = 0.0f;
    float slowEnv  = 0.0f;
};
