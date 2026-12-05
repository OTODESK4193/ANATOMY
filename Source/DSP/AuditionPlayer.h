#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include "AudioFileLoader.h"
#include <atomic>
#include <array>
#include <cmath>
#include <algorithm>

/**
 * AuditionPlayer (V1.3.4 Lock-Free RT-Safe Sample Preview Engine)
 *
 * スマートブラウザのワンクリック / 上下キー試聴専用プレイヤー。
 * - メッセージスレッドが試聴ファイルを読み込み・リサンプリングしてイミュータブルバッファを atomic 渡し
 * - オーディオスレッドはロックゼロ・メモリ確保/解放ゼロで再生し、使い終わったポインタを
 *   ロックフリー SPSC リングバッファ経由でメッセージスレッドへ返却して安全解放する。
 */
class AuditionPlayer final
{
public:
    AuditionPlayer() = default;

    ~AuditionPlayer()
    {
        if (auto* p = pendingBuffer.exchange(nullptr, std::memory_order_acq_rel))
            delete p;
        if (activeBuffer != nullptr)
        {
            delete activeBuffer;
            activeBuffer = nullptr;
        }
        collectGarbage();
    }

    void prepare(double sampleRate) noexcept
    {
        hostSampleRate.store(sampleRate > 0.0 ? sampleRate : 44100.0, std::memory_order_release);
        smoothedGain.reset(sampleRate > 0.0 ? sampleRate : 44100.0, 0.008);
        smoothedGain.setCurrentAndTargetValue(targetGain.load(std::memory_order_relaxed));
    }

    void setGain(float gain01) noexcept
    {
        targetGain.store(juce::jlimit(0.0f, 1.5f, gain01), std::memory_order_relaxed);
    }

    float getGain() const noexcept
    {
        return targetGain.load(std::memory_order_relaxed);
    }

    // メッセージスレッドから呼ぶ: 指定オーディオファイルを即座に試聴開始
    bool previewFile(const juce::File& file, juce::AudioFormatManager& fm)
    {
        collectGarbage();
        if (!file.existsAsFile()) return false;

        auto reader = AudioFileLoader::openReader(file, fm);
        if (reader == nullptr)
            return false;

        const double srcSr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
        const double dstSr = hostSampleRate.load(std::memory_order_acquire);

        // 試聴安全上限: 最大 12 秒
        const int maxSrcSamples = static_cast<int>(std::min<juce::int64>(
            reader->lengthInSamples, static_cast<juce::int64>(12.0 * srcSr)));
        juce::AudioBuffer<float> rawBuf;
        if (!AudioFileLoader::readBufferSafe(*reader, rawBuf, maxSrcSamples, 2))
            return false;

        auto* nextBuf = new AuditionBuffer();
        AudioFileLoader::resampleSafe(rawBuf, srcSr, dstSr, nextBuf->audio, 2);
        if (nextBuf->audio.getNumSamples() <= 0)
        {
            delete nextBuf;
            return false;
        }

        // 先に停止フラグを解除してから新バッファを公開（古い stopRequested が新試聴を即フェードアウトする競合を防止）
        stopRequested.store(false, std::memory_order_release);

        // 未消費の旧 pending があればメッセージスレッド上で即解放
        if (auto* unused = pendingBuffer.exchange(nextBuf, std::memory_order_acq_rel))
            delete unused;

        playingFlag.store(true, std::memory_order_release);
        playProgress.store(0.0f, std::memory_order_relaxed);
        return true;
    }

    // メッセージスレッドから呼ぶ: スムーズに試聴停止
    void stop() noexcept
    {
        if (auto* unused = pendingBuffer.exchange(nullptr, std::memory_order_acq_rel))
            delete unused;
        stopRequested.store(true, std::memory_order_release);
    }

    bool isPlaying() const noexcept { return playingFlag.load(std::memory_order_acquire); }
    float getPlayProgress() const noexcept { return playProgress.load(std::memory_order_relaxed); }

    // メッセージスレッド (timerCallback 等) から定期呼び出し: 使用済みバッファ解放
    void collectGarbage() noexcept
    {
        while (true)
        {
            const uint32_t r = retireReadIdx.load(std::memory_order_relaxed);
            const uint32_t w = retireWriteIdx.load(std::memory_order_acquire);
            if (r == w) break;

            AuditionBuffer* ptr = retireRing[r & kRetireMask];
            retireRing[r & kRetireMask] = nullptr;
            retireReadIdx.store(r + 1, std::memory_order_release);
            delete ptr;
        }
    }

    // オーディオスレッド (processBlock) から呼ぶ: RT完全安全・ロックフリー加算
    void processAndMix(juce::AudioBuffer<float>& output) noexcept
    {
        // 1. 新規バッファ到着チェック
        if (AuditionBuffer* incoming = pendingBuffer.exchange(nullptr, std::memory_order_acq_rel))
        {
            retireActiveOnAudioThread();
            activeBuffer = incoming;
            readPos = 0;
            fadeOutRemaining = 0;
            isFadingOut = false;
            stopRequested.store(false, std::memory_order_relaxed);
            playingFlag.store(true, std::memory_order_release);
        }

        // 2. 停止要求チェック (3ms クリックレスフェードアウト)
        if (stopRequested.exchange(false, std::memory_order_acq_rel))
        {
            if (activeBuffer != nullptr && !isFadingOut)
            {
                isFadingOut = true;
                fadeOutTotal = std::max(16, static_cast<int>(0.003 * hostSampleRate.load(std::memory_order_relaxed)));
                fadeOutRemaining = fadeOutTotal;
            }
            else if (activeBuffer == nullptr)
            {
                playingFlag.store(false, std::memory_order_release);
                playProgress.store(0.0f, std::memory_order_relaxed);
            }
        }

        if (activeBuffer == nullptr)
            return;

        const int totalSamples = activeBuffer->audio.getNumSamples();
        const int numSamples = output.getNumSamples();
        const int numOutCh = output.getNumChannels();
        if (totalSamples <= 0 || numSamples <= 0 || numOutCh <= 0)
            return;

        smoothedGain.setTargetValue(targetGain.load(std::memory_order_relaxed));

        const float* srcL = activeBuffer->audio.getReadPointer(0);
        const float* srcR = activeBuffer->audio.getReadPointer(1);
        float* dstL = output.getWritePointer(0);
        float* dstR = (numOutCh > 1) ? output.getWritePointer(1) : nullptr;

        const int fadeInLen  = std::min(32, totalSamples / 4);
        const int fadeOutLen = std::min(64, totalSamples / 3);

        for (int s = 0; s < numSamples; ++s)
        {
            if (readPos >= totalSamples)
            {
                retireActiveOnAudioThread();
                playingFlag.store(false, std::memory_order_release);
                playProgress.store(0.0f, std::memory_order_relaxed);
                return;
            }

            float g = smoothedGain.getNextValue();

            // 先頭・末尾の適応型マイクロディクリック（極短サンプルでも音量が潰れない）
            if (fadeInLen > 0 && readPos < fadeInLen)
                g *= static_cast<float>(readPos) / static_cast<float>(fadeInLen);

            const int rem = totalSamples - readPos;
            if (fadeOutLen > 0 && rem < fadeOutLen)
                g *= static_cast<float>(rem) / static_cast<float>(fadeOutLen);

            if (isFadingOut)
            {
                if (fadeOutRemaining <= 0)
                {
                    retireActiveOnAudioThread();
                    playingFlag.store(false, std::memory_order_release);
                    playProgress.store(0.0f, std::memory_order_relaxed);
                    return;
                }
                g *= static_cast<float>(fadeOutRemaining) / static_cast<float>(fadeOutTotal);
                --fadeOutRemaining;
            }

            dstL[s] += srcL[readPos] * g;
            if (dstR != nullptr)
                dstR[s] += srcR[readPos] * g;

            ++readPos;
        }

        playProgress.store(static_cast<float>(readPos) / static_cast<float>(totalSamples), std::memory_order_relaxed);
    }

private:
    struct AuditionBuffer
    {
        juce::AudioBuffer<float> audio;
    };

    void retireActiveOnAudioThread() noexcept
    {
        if (activeBuffer == nullptr) return;
        const uint32_t w = retireWriteIdx.load(std::memory_order_relaxed);
        const uint32_t r = retireReadIdx.load(std::memory_order_acquire);
        if ((w - r) < kRetireCapacity)
        {
            retireRing[w & kRetireMask] = activeBuffer;
            retireWriteIdx.store(w + 1, std::memory_order_release);
        }
        activeBuffer = nullptr;
        readPos = 0;
        isFadingOut = false;
        fadeOutRemaining = 0;
    }

    static constexpr uint32_t kRetireCapacity = 32;
    static constexpr uint32_t kRetireMask = kRetireCapacity - 1;

    std::atomic<double> hostSampleRate{ 44100.0 };
    std::atomic<float> targetGain{ 0.40f };
    std::atomic<AuditionBuffer*> pendingBuffer{ nullptr };
    std::atomic<bool> stopRequested{ false };
    std::atomic<bool> playingFlag{ false };
    std::atomic<float> playProgress{ 0.0f };

    AuditionBuffer* activeBuffer = nullptr; // Audio thread owned only
    int readPos = 0;
    bool isFadingOut = false;
    int fadeOutTotal = 128;
    int fadeOutRemaining = 0;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedGain{ 0.40f };

    std::array<AuditionBuffer*, kRetireCapacity> retireRing{};
    std::atomic<uint32_t> retireWriteIdx{ 0 };
    std::atomic<uint32_t> retireReadIdx{ 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AuditionPlayer)
};
