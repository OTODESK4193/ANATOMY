#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdint>

/**
 * PitchMode (V1.3.7)
 * 各レーン (Transient / Tonal / Layer) 独立のピッチシフトアルゴリズム切替。
 */
enum class PitchMode : int
{
    Resample = 0, // 高精度 4 点 Hermite リサンプリング (速度連動・遅延 0・アタック鋭さ 100% 維持)
    Stretch  = 1  // Signalsmith Stretch (MIT) による時間維持・高品位ピッチシフト (オフライン遅延 0 補正)
};

/**
 * PitchShiftEngine (V1.3.7)
 *
 * ANATOMY 全レーン共通のゼロレイテンシ・オフラインピッチシフト処理コア。
 * - Stretch モード: Signalsmith Stretch (MIT) をバックグラウンドで実行し、
 *   inputLatency + outputLatency を 1 サンプル精度でゼロ補正した同長バッファを生成。
 * - Resample モード: 4 点 Hermite 3 次補間でエイリアシングを抑えたリサンプリングを提供。
 */
class PitchShiftEngine final
{
public:
    /**
     * 4 点 Hermite 3 次補間 (Catmull-Rom スプライン)
     */
    static inline float readHermite(const float* src, int maxSamples, double pos) noexcept
    {
        if (maxSamples <= 0 || pos < 0.0 || pos >= static_cast<double>(maxSamples - 1))
            return 0.0f;

        const int i0 = static_cast<int>(pos);
        const float frac = static_cast<float>(pos - static_cast<double>(i0));
        const int im1 = (i0 > 0) ? (i0 - 1) : 0;
        const int i1  = (i0 + 1 < maxSamples) ? (i0 + 1) : (maxSamples - 1);
        const int i2  = (i0 + 2 < maxSamples) ? (i0 + 2) : (maxSamples - 1);

        const float ym1 = src[im1], y0 = src[i0], y1 = src[i1], y2 = src[i2];
        const float c0 = y0;
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * frac + c2) * frac + c1) * frac + c0;
    }

    /**
     * Signalsmith Stretch (MIT) による時間維持・遅延 0 補正ピッチシフト。
     * 入力と完全同一の長さ・チャンネル数 (最大 2ch) で出力する。
     * callingThread の終了要求で安全に途中中断 (return false) できる。
     */
    static bool processStretchOffline(const juce::AudioBuffer<float>& input,
                                      double sampleRate,
                                      float semitones,
                                      bool transientFastPreset,
                                      juce::AudioBuffer<float>& output,
                                      juce::Thread* callingThread = nullptr,
                                      const std::atomic<uint32_t>* cancelMask = nullptr,
                                      uint32_t cancelBit = 0);

    /**
     * 高精度 4 点 Hermite リサンプリング（波形スコープ / オフライン描画用）。
     * anchorSample (トリム開始位置) を基準点として、それ以降を速度 ratio = 2^(st/12) で再標本化する。
     */
    static void applyResampleInPlace(juce::AudioBuffer<float>& buffer,
                                     float semitones,
                                     int anchorSample = 0);
};
