#include "PitchShiftEngine.h"
#include <cmath>
#include <algorithm>
#include <array>

#if defined(_MSC_VER)
 #pragma warning(push)
 #pragma warning(disable: 4244 4267 4305 4458)
#endif
#include "../third_party/signalsmith-stretch/signalsmith-stretch.h"
#if defined(_MSC_VER)
 #pragma warning(pop)
#endif

bool PitchShiftEngine::processStretchOffline(const juce::AudioBuffer<float>& input,
                                             double sampleRate,
                                             float semitones,
                                             bool transientFastPreset,
                                             juce::AudioBuffer<float>& output,
                                             juce::Thread* callingThread,
                                             const std::atomic<uint32_t>* cancelMask,
                                             uint32_t cancelBit)
{
    auto isAborted = [&]() noexcept -> bool {
        if (callingThread != nullptr && callingThread->threadShouldExit())
            return true;
        if (cancelMask != nullptr && cancelBit != 0u
            && (cancelMask->load(std::memory_order_acquire) & cancelBit) != 0u)
            return true;
        return false;
    };
    const int numSamples = input.getNumSamples();
    const int numChannels = std::min(2, input.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
    {
        output.setSize(0, 0);
        return true;
    }

    // ほぼ 0st なら完全バイパス (原音ビット一致)
    if (std::abs(semitones) < 0.01f)
    {
        output.setSize(numChannels, numSamples, false, false, false);
        for (int ch = 0; ch < numChannels; ++ch)
            output.copyFrom(ch, 0, input, ch, 0, numSamples);
        return true;
    }

    const float sr = static_cast<float>((sampleRate > 0.0) ? sampleRate : 44100.0);

    signalsmith::stretch::SignalsmithStretch<float> stretch(1337);
    if (transientFastPreset)
    {
        // Transient 向け高速応答プリセット (約 45ms 窓 / 11ms 間隔): プリリンギングを抑えつつ時間軸維持
        const int blockSmp = std::max(256, static_cast<int>(std::round(sr * 0.045f)));
        const int intervalSmp = std::max(64, static_cast<int>(std::round(sr * 0.011f)));
        stretch.configure(numChannels, blockSmp, intervalSmp, false);
        // Transient は高域のクリック重心まで明瞭にシフトさせるため上限を広めに設定
        const float limit = juce::jlimit(0.0f, 0.48f, 14000.0f / sr);
        stretch.setTransposeSemitones(semitones, limit);
    }
    else
    {
        // Tonal / Layer 向け高解像度プリセット (120ms 窓 / 30ms 間隔)
        stretch.presetDefault(numChannels, sr, false);
        const float limit = juce::jlimit(0.0f, 0.45f, 8000.0f / sr);
        stretch.setTransposeSemitones(semitones, limit);
    }

    const int totalLatency = std::max(0, stretch.inputLatency() + stretch.outputLatency());
    const int totalLen = numSamples + totalLatency;

    juce::AudioBuffer<float> inPad(numChannels, totalLen);
    inPad.clear();
    for (int ch = 0; ch < numChannels; ++ch)
        inPad.copyFrom(ch, 0, input, ch, 0, numSamples);

    juce::AudioBuffer<float> outPad(numChannels, totalLen);
    outPad.clear();

    constexpr int kChunk = 2048;
    std::array<const float*, 2> inPtrs{ nullptr, nullptr };
    std::array<float*, 2> outPtrs{ nullptr, nullptr };

    int pos = 0;
    while (pos < totalLen)
    {
        if (isAborted())
            return false;

        const int len = std::min(kChunk, totalLen - pos);
        for (int ch = 0; ch < numChannels; ++ch)
        {
            inPtrs[static_cast<size_t>(ch)]  = inPad.getReadPointer(ch) + pos;
            outPtrs[static_cast<size_t>(ch)] = outPad.getWritePointer(ch) + pos;
        }

        stretch.process(inPtrs.data(), len, outPtrs.data(), len);
        pos += len;
    }

    if (isAborted())
        return false;

    output.setSize(numChannels, numSamples, false, false, false);
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* src = outPad.getReadPointer(ch) + totalLatency;
        float* dst = output.getWritePointer(ch);
        for (int i = 0; i < numSamples; ++i)
            dst[i] = std::isfinite(src[i]) ? src[i] : 0.0f;
    }

    return true;
}

void PitchShiftEngine::applyResampleInPlace(juce::AudioBuffer<float>& buffer,
                                            float semitones,
                                            int anchorSample)
{
    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    if (numSamples <= 1 || numCh <= 0 || std::abs(semitones) < 0.01f)
        return;

    const double ratio = std::pow(2.0, static_cast<double>(semitones) / 12.0);
    const int anchor = juce::jlimit(0, numSamples - 1, anchorSample);

    juce::AudioBuffer<float> copy(buffer);
    buffer.clear();

    for (int ch = 0; ch < numCh; ++ch)
    {
        const float* src = copy.getReadPointer(ch);
        float* dst = buffer.getWritePointer(ch);

        // anchor より前はそのまま保持し、anchor 以降を ratio 倍速で高精度 4 点 Hermite 再標本化
        if (anchor > 0)
            std::copy(src, src + anchor, dst);

        for (int s = anchor; s < numSamples; ++s)
        {
            const double rel = static_cast<double>(s - anchor);
            const double srcIdx = static_cast<double>(anchor) + rel * ratio;
            if (srcIdx >= static_cast<double>(numSamples - 1))
                break;
            dst[s] = readHermite(src, numSamples, srcIdx);
        }
    }
}
