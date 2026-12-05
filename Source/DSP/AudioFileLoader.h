#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <memory>

/**
 * AudioFileLoader (V1.3.6)
 *
 * 各種オーディオファイルの堅牢な読み込み・フィルタリング・安全リサンプリングを集約するヘルパー。
 * - macOS AppleDouble (._*) や __MACOSX メタデータファイルを除外
 * - 拡張子不一致ファイルに対するストリーム自動判定フォールバック
 * - MP3 等の推定長誤差で末尾不足が発生してもデコード済み音声を破棄しないチャンク安全読込
 * - LagrangeInterpolator の入力境界チェック付き (wrapAround=0) 安全リサンプリング & NaN サニタイズ
 */
namespace AudioFileLoader
{
    inline bool isIgnoredSystemAudioFile(const juce::File& file) noexcept
    {
        const juce::String name = file.getFileName();
        if (name.isEmpty())
            return true;

        // macOS AppleDouble リソースフォーク (._*.wav 等) や Unix 隠しファイル (.*)
        if (name.startsWithChar('.'))
            return true;

        // macOS ZIP 解凍時に生成される __MACOSX ディレクトリ配下
        const juce::String fullPath = file.getFullPathName();
        if (fullPath.containsIgnoreCase("\\__MACOSX\\") || fullPath.containsIgnoreCase("/__MACOSX/"))
            return true;

        return false;
    }

    inline std::unique_ptr<juce::AudioFormatReader> openReader(const juce::File& file,
                                                               juce::AudioFormatManager& fm)
    {
        if (!file.existsAsFile() || isIgnoredSystemAudioFile(file) || file.getSize() <= 0)
            return nullptr;

        // 1. 通常パス: 拡張子一致フォーマットからオープン
        std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
        if (reader != nullptr && reader->lengthInSamples > 0 && reader->numChannels > 0)
            return reader;

        // 2. フォールバック: 拡張子と中身が異なるファイル (例: 実体MP3/FLACの.wav) をヘッダ自動判定で救済
        if (auto stream = file.createInputStream())
        {
            std::unique_ptr<juce::AudioFormatReader> fallback(fm.createReaderFor(std::move(stream)));
            if (fallback != nullptr && fallback->lengthInSamples > 0 && fallback->numChannels > 0)
                return fallback;
        }

        return nullptr;
    }

    // 非有限値 (NaN / Inf) を 0.0f に安全化
    inline void sanitizeBuffer(juce::AudioBuffer<float>& buf) noexcept
    {
        const int numCh = buf.getNumChannels();
        const int numSmp = buf.getNumSamples();
        for (int ch = 0; ch < numCh; ++ch)
        {
            float* ptr = buf.getWritePointer(ch);
            for (int i = 0; i < numSmp; ++i)
            {
                if (!std::isfinite(ptr[i]))
                    ptr[i] = 0.0f;
            }
        }
    }

    /**
     * チャンク単位で安全にオーディオを読み込む。
     * MP3 の概算長誤差等で末尾チャンクが false を返しても、それまでに正常デコードできた
     * サンプルを保持して返す（部分成功救済）。
     */
    inline bool readBufferSafe(juce::AudioFormatReader& reader,
                               juce::AudioBuffer<float>& dest,
                               int maxSamplesToRead,
                               int maxChannels = 2)
    {
        if (reader.lengthInSamples <= 0 || reader.numChannels == 0 || maxSamplesToRead <= 0)
            return false;

        const int totalTarget = static_cast<int>(std::min<juce::int64>(reader.lengthInSamples, maxSamplesToRead));
        const int numCh = std::max(1, std::min<int>(maxChannels, static_cast<int>(reader.numChannels)));
        if (totalTarget <= 0)
            return false;

        dest.setSize(numCh, totalTarget, false, true, false);
        dest.clear();

        // 1024 サンプル単位の連続ストリーム読込 (MP3 シークを回避しつつ末尾誤差でも直前まで完全回収)
        constexpr int kChunkSize = 1024;
        int samplesRead = 0;
        juce::AudioBuffer<float> chunkBuf(numCh, kChunkSize);

        while (samplesRead < totalTarget)
        {
            const int toRead = std::min(kChunkSize, totalTarget - samplesRead);
            chunkBuf.clear(0, toRead);

            if (reader.read(&chunkBuf, 0, toRead, samplesRead, true, numCh > 1))
            {
                for (int ch = 0; ch < numCh; ++ch)
                    dest.copyFrom(ch, samplesRead, chunkBuf, ch, 0, toRead);
                samplesRead += toRead;
                continue;
            }

            // チャンク途中で EOF (例: MP3 の推定長オーバー):
            // 浮動小数点リーダー (MP3Reader 等) は直前まで有効サンプルを書き込んで末尾をゼロ埋めしているため回収可能
            if (reader.usesFloatingPointData)
            {
                int lastNonZero = -1;
                for (int ch = 0; ch < numCh; ++ch)
                {
                    const float* ptr = chunkBuf.getReadPointer(ch);
                    for (int i = toRead - 1; i >= 0; --i)
                    {
                        if (std::isfinite(ptr[i]) && std::abs(ptr[i]) > 1.0e-7f)
                        {
                            if (i > lastNonZero) lastNonZero = i;
                            break;
                        }
                    }
                }
                if (lastNonZero >= 0)
                {
                    const int usable = std::min(toRead, lastNonZero + 1);
                    for (int ch = 0; ch < numCh; ++ch)
                        dest.copyFrom(ch, samplesRead, chunkBuf, ch, 0, usable);
                    samplesRead += usable;
                }
            }
            break;
        }

        if (samplesRead <= 0)
        {
            dest.setSize(0, 0);
            return false;
        }

        if (samplesRead < totalTarget)
            dest.setSize(numCh, samplesRead, true, false, false);

        sanitizeBuffer(dest);
        return true;
    }

    /**
     * LagrangeInterpolator による境界安全なリサンプリング。
     * numInputSamplesAvailable と wrapAround=0 を明示してバッファ外アクセスを完全防止する。
     */
    inline void resampleSafe(const juce::AudioBuffer<float>& src,
                             double srcSr,
                             double dstSr,
                             juce::AudioBuffer<float>& dst,
                             int targetChannels = 0)
    {
        const int srcChCount = src.getNumChannels();
        const int srcLen = src.getNumSamples();
        const int outCh = (targetChannels > 0) ? targetChannels : srcChCount;

        if (srcChCount <= 0 || srcLen <= 0 || outCh <= 0)
        {
            dst.setSize(0, 0);
            return;
        }

        if (srcSr <= 0.0 || dstSr <= 0.0 || std::abs(srcSr - dstSr) <= 1.0)
        {
            dst.setSize(outCh, srcLen, false, true, false);
            for (int ch = 0; ch < outCh; ++ch)
                dst.copyFrom(ch, 0, src, std::min(ch, srcChCount - 1), 0, srcLen);
            return;
        }

        const double ratio = srcSr / dstSr;
        const int dstLen = std::max(1, static_cast<int>(std::round(static_cast<double>(srcLen) / ratio)));
        dst.setSize(outCh, dstLen, false, true, false);
        dst.clear();

        for (int ch = 0; ch < outCh; ++ch)
        {
            const int sCh = std::min(ch, srcChCount - 1);
            juce::LagrangeInterpolator interp;
            interp.reset();
            interp.process(ratio, src.getReadPointer(sCh), dst.getWritePointer(ch), dstLen, srcLen, 0);
        }

        sanitizeBuffer(dst);
    }
}
