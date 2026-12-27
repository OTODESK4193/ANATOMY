// ==========================================
// File: WaveformComponent.cpp
// 精密オシロスコープ波形描画・HiDPIキャッシュ・ステレオ3層Peak/RMS/輪郭・動的ルーラー・プレイヘッド
// ==========================================
#include "WaveformComponent.h"
#include "../PluginProcessor.h"
#include "../DSP/TransientReplacer.h" // calculateFadeGain
#include <cmath>
#include <algorithm>

namespace
{
    inline double chooseNiceTimeStepMs(double visibleMs, float widthPx) noexcept
    {
        if (visibleMs <= 0.0 || widthPx <= 20.0f) return 100.0;
        const double targetTickCount = std::max(2.0, static_cast<double>(widthPx) / 78.0);
        const double rawStep = visibleMs / targetTickCount;
        static constexpr double kSteps[] = {
            0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 25.0, 50.0,
            100.0, 200.0, 250.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0
        };
        for (double s : kSteps)
            if (s >= rawStep) return s;
        return 10000.0;
    }

    inline juce::String formatRulerMs(double ms)
    {
        if (ms >= 1000.0)
        {
            const double sec = ms * 0.001;
            return (std::abs(sec - std::round(sec)) < 0.05)
                ? (juce::String(static_cast<int>(std::round(sec))) + "s")
                : (juce::String(sec, 2) + "s");
        }
        if (ms < 10.0 && std::abs(ms - std::round(ms)) > 0.05)
            return juce::String(ms, 1) + "ms";
        return juce::String(static_cast<int>(std::round(ms))) + "ms";
    }

    inline float evalCatmullRom(float p0, float p1, float p2, float p3, float t) noexcept
    {
        const float t2 = t * t;
        const float t3 = t2 * t;
        return 0.5f * ((2.0f * p1)
            + (-p0 + p2) * t
            + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
            + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    }
}

WaveformComponent::WaveformComponent()
{
    componentRatios.clear();
}

juce::Colour WaveformComponent::getLaneAccentColour() const noexcept
{
    if (laneIndex == 1) return AnatomyColors::accentTransient;
    if (laneIndex == 2) return AnatomyColors::accentTonal;
    if (laneIndex == 3) return AnatomyColors::peach;
    return AnatomyColors::accentFull;
}

void WaveformComponent::setLaneProperties(AnatomyAudioProcessor& p, int laneIdx) noexcept
{
    const juce::ScopedLock sl(renderLock);
    processor = &p;
    laneIndex = laneIdx;
}

bool WaveformComponent::isLoopOverlayActive() const noexcept
{
    return laneIndex == 0
        && processor != nullptr
        && processor->getSeparationMode() == SeparationMode::Sampler
        && processor->isSamplerLoopEnabled();
}

void WaveformComponent::setPlayheadMs(float ms) noexcept
{
    const bool wasActive = (playheadMs >= 0.0f);
    const bool nowActive = (ms >= 0.0f);
    if (!wasActive && !nowActive)
        return;
    if (wasActive && nowActive && std::abs(playheadMs - ms) < 0.05f)
        return;

    playheadMs = ms;
    repaint();
}

void WaveformComponent::setBuffer(const juce::AudioBuffer<float>& buffer, bool forceAutoFit)
{
    const juce::ScopedLock sl(renderLock);
    int numS = buffer.getNumSamples();
    int numCh = buffer.getNumChannels();

    if (numS == 0 || numCh == 0)
    {
        if (internalBuffer.getNumSamples() != 0 || internalBuffer.getNumChannels() != 0)
            internalBuffer.setSize(0, 0);
        cachedPeakLinear = 0.0f;
        cachedPeakDbfs = -100.0f;
        hasInitializedZoom = false;
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
        needsWaveformCacheUpdate = true;
        repaint();
        return;
    }

    bool isDifferentLength = (internalBuffer.getNumSamples() != numS || internalBuffer.getNumChannels() != numCh);
    internalBuffer.makeCopyOf(buffer);

    // ステレオ両チャンネル最大ピークを1回だけ事前算出
    float peak = 0.0f;
    for (int ch = 0; ch < numCh; ++ch)
    {
        const float* ptr = internalBuffer.getReadPointer(ch);
        for (int i = 0; i < numS; ++i)
        {
            const float a = std::abs(ptr[i]);
            if (a > peak) peak = a;
        }
    }
    cachedPeakLinear = peak;
    cachedPeakDbfs = (peak > 1.0e-5f) ? (20.0f * std::log10(peak)) : -100.0f;

    if (isDifferentLength || !hasInitializedZoom || forceAutoFit)
    {
        autoFitToContent();
        hasInitializedZoom = true;
    }
    needsWaveformCacheUpdate = true;
    repaint();
}

void WaveformComponent::autoFitToContent()
{
    needsWaveformCacheUpdate = true;
    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0 || sampleRate <= 0.0)
    {
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
        return;
    }

    const double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    const float* dataL = internalBuffer.getReadPointer(0);
    const float* dataR = (numChannels > 1) ? internalBuffer.getReadPointer(1) : dataL;

    float maxPeak = 0.0f;
    int maxPeakSample = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        const float a = std::max(std::abs(dataL[i]), std::abs(dataR[i]));
        if (a > maxPeak)
        {
            maxPeak = a;
            maxPeakSample = i;
        }
    }

    if (maxPeak < 0.001f)
    {
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
        return;
    }

    if (laneIndex == 1)
    {
        const int blockSmp = std::max(16, static_cast<int>(0.003 * sampleRate));
        const float activeThr = maxPeak * 0.04f;

        int firstBlockStart = -1;
        int lastBlockEnd = -1;
        for (int s = 0; s < numSamples; s += blockSmp)
        {
            const int sEnd = std::min(numSamples, s + blockSmp);
            float blkPeak = 0.0f;
            for (int k = s; k < sEnd; ++k)
                blkPeak = std::max(blkPeak, std::max(std::abs(dataL[k]), std::abs(dataR[k])));

            if (blkPeak >= activeThr)
            {
                if (firstBlockStart < 0) firstBlockStart = s;
                lastBlockEnd = sEnd;
            }
        }

        int firstSample = (firstBlockStart >= 0) ? firstBlockStart : maxPeakSample;
        int lastSample  = (lastBlockEnd > firstSample) ? (lastBlockEnd - 1) : maxPeakSample;

        if (firstBlockStart >= 0)
        {
            const int fLimit = std::min(numSamples, firstBlockStart + blockSmp);
            for (int k = firstBlockStart; k < fLimit; ++k)
            {
                if (std::max(std::abs(dataL[k]), std::abs(dataR[k])) >= activeThr)
                {
                    firstSample = k;
                    break;
                }
            }
            const int lStart = std::max(0, lastBlockEnd - blockSmp);
            for (int k = lastBlockEnd - 1; k >= lStart; --k)
            {
                if (std::max(std::abs(dataL[k]), std::abs(dataR[k])) >= activeThr)
                {
                    lastSample = k;
                    break;
                }
            }
        }

        const double firstMs = (static_cast<double>(firstSample) / sampleRate) * 1000.0;
        const double lastMs  = (static_cast<double>(lastSample) / sampleRate) * 1000.0;
        const double spanMs  = std::max(12.0, lastMs - firstMs);

        const double padLeftMs  = (firstMs < 5.0) ? 0.0 : std::max(8.0, spanMs * 0.14);
        const double padRightMs = std::max(12.0, spanMs * 0.22);

        const double fitStartMs   = std::max(0.0, firstMs - padLeftMs);
        const double fitEndMs     = std::min(totalMs, lastMs + padRightMs);
        const double targetViewMs = std::max(25.0, fitEndMs - fitStartMs);

        if (targetViewMs < totalMs * 0.96)
        {
            zoomLevel = juce::jlimit(zoomMin, zoomMax, static_cast<float>(totalMs / targetViewMs));
            const double visibleMs = totalMs / static_cast<double>(zoomLevel);
            viewOffsetMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, totalMs - visibleMs), fitStartMs));
        }
        else
        {
            zoomLevel = 1.0f;
            viewOffsetMs = 0.0f;
        }
        return;
    }

    const float threshold = maxPeak * 0.008f;
    int lastActiveSample = numSamples - 1;
    for (int i = numSamples - 1; i >= 0; --i)
    {
        if (std::max(std::abs(dataL[i]), std::abs(dataR[i])) >= threshold)
        {
            lastActiveSample = i;
            break;
        }
    }

    double activeMs = std::max(10.0, (static_cast<double>(lastActiveSample) / sampleRate) * 1000.0);
    double targetViewMs = activeMs * 1.15;
    if (targetViewMs < totalMs * 0.9)
        zoomLevel = juce::jlimit(zoomMin, zoomMax, static_cast<float>(totalMs / targetViewMs));
    else
        zoomLevel = 1.0f;

    viewOffsetMs = 0.0f;
}

void WaveformComponent::setOffsets(float startMs, float endMs, double sr) noexcept
{
    const juce::ScopedLock sl(renderLock);
    if (currentDragMode == DragMode::StartMarker || currentDragMode == DragMode::EndMarker)
        return;

    float resolvedEndMs = endMs;
    if (resolvedEndMs <= 0.0f && internalBuffer.getNumSamples() > 0 && sr > 0.0)
        resolvedEndMs = static_cast<float>((static_cast<double>(internalBuffer.getNumSamples()) / sr) * 1000.0);

    if (std::abs(startOffsetMs - startMs) < 0.001f && std::abs(endOffsetMs - resolvedEndMs) < 0.001f && sampleRate == sr)
        return;

    startOffsetMs = startMs;
    endOffsetMs = resolvedEndMs;
    sampleRate = sr;
    repaint();
}

void WaveformComponent::setFade(float inMs, float outMs, float inTension, float outTension) noexcept
{
    const juce::ScopedLock sl(renderLock);
    if (currentDragMode == DragMode::FadeInHandle || currentDragMode == DragMode::FadeOutHandle ||
        currentDragMode == DragMode::FadeInTension || currentDragMode == DragMode::FadeOutTension)
        return;

    if (fadeInMs == inMs && fadeOutMs == outMs && fadeInTension == inTension && fadeOutTension == outTension)
        return;

    fadeInMs = inMs;
    fadeOutMs = outMs;
    fadeInTension = inTension;
    fadeOutTension = outTension;
    repaint();
}

void WaveformComponent::setRatioData(const std::vector<float>& ratios) noexcept
{
    const juce::ScopedLock sl(renderLock);
    componentRatios = ratios;
    needsWaveformCacheUpdate = true;
    repaint();
}

float WaveformComponent::getMsFromX(float x) const noexcept
{
    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0 || sampleRate <= 0.0 || getWidth() <= 0) return 0.0f;

    double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    double visibleMs = totalMs / static_cast<double>(zoomLevel);
    return static_cast<float>(viewOffsetMs + (static_cast<double>(x) / static_cast<double>(getWidth())) * visibleMs);
}

float WaveformComponent::getXFromMs(float ms) const noexcept
{
    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0 || sampleRate <= 0.0 || getWidth() <= 0) return 0.0f;

    double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    double visibleMs = totalMs / static_cast<double>(zoomLevel);
    if (visibleMs <= 0.0) return 0.0f;

    return static_cast<float>(((static_cast<double>(ms) - viewOffsetMs) / visibleMs) * static_cast<double>(getWidth()));
}

float WaveformComponent::findZeroCrossingMs(float targetMs, float magnetPixels) const noexcept
{
    const juce::ScopedLock sl(renderLock);
    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples <= 1 || numChannels == 0 || sampleRate <= 0.0) return targetMs;

    const float* data = internalBuffer.getReadPointer(0);
    int targetSample = static_cast<int>((targetMs / 1000.0f) * sampleRate);
    targetSample = juce::jlimit(0, numSamples - 1, targetSample);

    double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    double visibleMs = totalMs / static_cast<double>(zoomLevel);
    double msPerPixel = visibleMs / static_cast<double>(std::max(1, getWidth()));
    int magnetSamples = static_cast<int>((magnetPixels * msPerPixel / 1000.0) * sampleRate);
    magnetSamples = juce::jlimit(4, 256, magnetSamples);

    int startRange = std::max(0, targetSample - magnetSamples);
    int endRange = std::min(numSamples - 2, targetSample + magnetSamples);

    float maxAbsInWindow = 0.0f;
    for (int s = startRange; s <= endRange; ++s)
    {
        float a = std::abs(data[s]);
        if (a > maxAbsInWindow) maxAbsInWindow = a;
    }
    if (maxAbsInWindow < 0.0005f) return targetMs;

    int bestZeroCrossingS = -1;
    float bestFrac = 0.0f;
    int bestDist = 1000000;

    for (int s = startRange; s <= endRange; ++s)
    {
        float v0 = data[s];
        float v1 = data[s + 1];
        if ((v0 <= 0.0f && v1 >= 0.0f) || (v0 >= 0.0f && v1 <= 0.0f))
        {
            int dist = std::abs(s - targetSample);
            if (dist < bestDist)
            {
                bestDist = dist;
                bestZeroCrossingS = s;
                float diff = v1 - v0;
                bestFrac = (std::abs(diff) > 1.0e-7f) ? juce::jlimit(0.0f, 1.0f, -v0 / diff) : 0.0f;
            }
        }
    }

    if (bestZeroCrossingS >= 0)
    {
        double exactSample = static_cast<double>(bestZeroCrossingS) + static_cast<double>(bestFrac);
        return static_cast<float>((exactSample / sampleRate) * 1000.0);
    }

    return targetMs;
}

void WaveformComponent::renderWaveformCache(float scaleFactor)
{
    const juce::ScopedLock sl(renderLock);

    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0) return;

    const float clampedScale = juce::jlimit(1.0f, 3.0f, scaleFactor);
    const int physW = std::max(1, static_cast<int>(std::round(static_cast<float>(w) * clampedScale)));
    const int physH = std::max(1, static_cast<int>(std::round(static_cast<float>(h) * clampedScale)));

    if (cachedWaveformImage.isNull() || cachedWaveformImage.getWidth() != physW || cachedWaveformImage.getHeight() != physH)
        cachedWaveformImage = juce::Image(juce::Image::ARGB, physW, physH, true);
    else
        cachedWaveformImage.clear(juce::Rectangle<int>(0, 0, physW, physH), juce::Colours::transparentBlack);

    cachedScaleFactor = clampedScale;

    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0 || sampleRate <= 0.0)
    {
        needsWaveformCacheUpdate = false;
        return;
    }

    juce::Graphics g(cachedWaveformImage);
    g.addTransform(juce::AffineTransform::scale(clampedScale));

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float mid = fh * 0.5f;
    const float ampScale = std::max(4.0f, mid - 5.0f);

    const float* dataL = internalBuffer.getReadPointer(0);
    const float* dataR = (numChannels > 1) ? internalBuffer.getReadPointer(1) : dataL;

    const double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    const double visibleMs = totalMs / static_cast<double>(zoomLevel);

    int startSampleIdx = static_cast<int>((viewOffsetMs / 1000.0) * sampleRate);
    int endSampleIdx = static_cast<int>(((viewOffsetMs + visibleMs) / 1000.0) * sampleRate);
    startSampleIdx = juce::jlimit(0, numSamples - 1, startSampleIdx);
    endSampleIdx = juce::jlimit(1, numSamples, endSampleIdx);

    const int visibleSampleCount = std::max(1, endSampleIdx - startSampleIdx);
    const float samplesPerPixel = static_cast<float>(visibleSampleCount) / fw;
    const bool isBeforeMode = (processor != nullptr && processor->beforeAfterBypasser.julesIsBeforeBypassed());
    const juce::Colour waveColour = getLaneAccentColour();

    if (samplesPerPixel >= 1.0f)
    {
        if (laneIndex == 0 && !isBeforeMode && !componentRatios.empty())
        {
            // FullMix 3色 (Transient=Cyan, Layer=Amber, Tonal=Magenta) 高精細ステレオ統合 + クリスプ輪郭
            const bool hasDualRatios = (componentRatios.size() >= static_cast<size_t>(numSamples * 2));
            const int cols = physW;
            const float invScale = 1.0f / clampedScale;

            juce::Path upperOutline, lowerOutline;
            for (int col = 0; col < cols; ++col)
            {
                const float xLog = static_cast<float>(col) * invScale;
                int s0 = startSampleIdx + static_cast<int>((static_cast<double>(col) / static_cast<double>(cols)) * visibleSampleCount);
                int s1 = startSampleIdx + static_cast<int>((static_cast<double>(col + 1) / static_cast<double>(cols)) * visibleSampleCount);
                s0 = juce::jlimit(0, numSamples - 1, s0);
                s1 = juce::jlimit(s0 + 1, numSamples, s1);

                float minV = 0.0f, maxV = 0.0f;
                float sumRTrans = 0.0f, sumRLayer = 0.0f;
                int rCount = 0;

                for (int s = s0; s < s1; ++s)
                {
                    const float vl = dataL[s];
                    const float vr = dataR[s];
                    const float hi = std::max(vl, vr);
                    const float lo = std::min(vl, vr);
                    if (hi > maxV) maxV = hi;
                    if (lo < minV) minV = lo;
                }

                // 比率は区間内を軽く平均してバンディングを防止
                const int step = std::max(1, (s1 - s0) / 8);
                for (int s = s0; s < s1; s += step)
                {
                    if (hasDualRatios)
                    {
                        sumRTrans += componentRatios[static_cast<size_t>(s) * 2];
                        sumRLayer += componentRatios[static_cast<size_t>(s) * 2 + 1];
                    }
                    else if (static_cast<size_t>(s) < componentRatios.size())
                    {
                        sumRTrans += componentRatios[static_cast<size_t>(s)];
                    }
                    ++rCount;
                }
                const float rTrans = (rCount > 0) ? (sumRTrans / static_cast<float>(rCount)) : 0.0f;
                const float rLayer = (rCount > 0) ? (sumRLayer / static_cast<float>(rCount)) : 0.0f;

                const float yTop = mid - juce::jlimit(-1.05f, 1.05f, maxV) * ampScale;
                const float yBtm = mid - juce::jlimit(-1.05f, 1.05f, minV) * ampScale;
                const float peak = std::min(1.05f, std::max(std::abs(maxV), std::abs(minV)));
                const float totalH = peak * ampScale;
                const float yTrans = std::min(totalH, totalH * rTrans);
                const float yLayer = std::min(totalH - yTrans, totalH * rLayer);

                if (col == 0)
                {
                    upperOutline.startNewSubPath(xLog, yTop);
                    lowerOutline.startNewSubPath(xLog, yBtm);
                }
                else
                {
                    upperOutline.lineTo(xLog, yTop);
                    lowerOutline.lineTo(xLog, yBtm);
                }

                const float colW = std::max(1.15f, invScale * 1.15f);
                const bool light = AnatomyColors::isLight;
                if (yTrans > 0.35f)
                {
                    g.setColour(AnatomyColors::accentTransient.withAlpha(light ? 0.90f : 0.96f));
                    g.fillRect(xLog, mid - yTrans, colW, yTrans * 2.0f);
                }
                if (yLayer > 0.35f)
                {
                    g.setColour(AnatomyColors::peach.withAlpha(light ? 0.88f : 0.94f));
                    g.fillRect(xLog, mid - (yTrans + yLayer), colW, yLayer);
                    g.fillRect(xLog, mid + yTrans, colW, yLayer);
                }
                const float yInner = yTrans + yLayer;
                g.setColour(AnatomyColors::accentTonal.withAlpha(light ? 0.86f : 0.92f));
                if (yTop < mid - yInner)
                    g.fillRect(xLog, yTop, colW, (mid - yInner) - yTop);
                if (yBtm > mid + yInner)
                    g.fillRect(xLog, mid + yInner, colW, yBtm - (mid + yInner));
            }

            // 外郭の鮮明クリスプ輪郭線 (Direct2D 細線消失を防止)
            g.setColour(AnatomyColors::text.withAlpha(AnatomyColors::isLight ? 0.62f : 0.72f));
            g.strokePath(upperOutline, juce::PathStrokeType(1.15f));
            g.strokePath(lowerOutline, juce::PathStrokeType(1.15f));
        }
        else
        {
            // ステレオ統合 3 層精密オシロスコープ描画 (Peak 外殻 + RMS コア + 1px クリスプ輪郭)
            const int cols = std::min(physW, 1800);
            const float stepX = fw / static_cast<float>(std::max(1, cols - 1));

            std::vector<float> topY(static_cast<size_t>(cols));
            std::vector<float> btmY(static_cast<size_t>(cols));
            std::vector<float> rmsH(static_cast<size_t>(cols));

            for (int col = 0; col < cols; ++col)
            {
                int s0 = startSampleIdx + static_cast<int>((static_cast<double>(col) / static_cast<double>(cols)) * visibleSampleCount);
                int s1 = startSampleIdx + static_cast<int>((static_cast<double>(col + 1) / static_cast<double>(cols)) * visibleSampleCount);
                s0 = juce::jlimit(0, numSamples - 1, s0);
                s1 = juce::jlimit(s0 + 1, numSamples, s1);

                float minV = 0.0f, maxV = 0.0f;
                double sumSq = 0.0;
                const int cnt = s1 - s0;
                for (int s = s0; s < s1; ++s)
                {
                    const float vl = dataL[s];
                    const float vr = dataR[s];
                    const float hi = std::max(vl, vr);
                    const float lo = std::min(vl, vr);
                    if (hi > maxV) maxV = hi;
                    if (lo < minV) minV = lo;
                    sumSq += 0.5 * (static_cast<double>(vl) * vl + static_cast<double>(vr) * vr);
                }

                const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(std::max(1, cnt))));
                topY[static_cast<size_t>(col)] = mid - juce::jlimit(-1.05f, 1.05f, maxV) * ampScale;
                btmY[static_cast<size_t>(col)] = mid - juce::jlimit(-1.05f, 1.05f, minV) * ampScale;
                rmsH[static_cast<size_t>(col)] = std::min(ampScale, rms * ampScale);
            }

            // 1. Peak 外殻ポリゴン (上下対称グラデーション)
            juce::Path peakPoly, upperEdge, lowerEdge, rmsPoly;
            peakPoly.preallocateSpace(cols * 2 + 4);
            rmsPoly.preallocateSpace(cols * 2 + 4);

            for (int col = 0; col < cols; ++col)
            {
                const float xLog = static_cast<float>(col) * stepX;
                const float yt = topY[static_cast<size_t>(col)];
                const float yb = btmY[static_cast<size_t>(col)];
                const float yr = mid - rmsH[static_cast<size_t>(col)];
                if (col == 0)
                {
                    peakPoly.startNewSubPath(xLog, yt);
                    upperEdge.startNewSubPath(xLog, yt);
                    lowerEdge.startNewSubPath(xLog, yb);
                    rmsPoly.startNewSubPath(xLog, yr);
                }
                else
                {
                    peakPoly.lineTo(xLog, yt);
                    upperEdge.lineTo(xLog, yt);
                    lowerEdge.lineTo(xLog, yb);
                    rmsPoly.lineTo(xLog, yr);
                }
            }
            for (int col = cols - 1; col >= 0; --col)
            {
                const float xLog = static_cast<float>(col) * stepX;
                peakPoly.lineTo(xLog, btmY[static_cast<size_t>(col)]);
                rmsPoly.lineTo(xLog, mid + rmsH[static_cast<size_t>(col)]);
            }
            peakPoly.closeSubPath();
            rmsPoly.closeSubPath();

            // Peak 塗り (実効 opacity 1.0 基準・全12テーマ高視認バランス)
            const bool light = AnatomyColors::isLight;
            const juce::Colour peakCol = light ? waveColour.darker(0.08f) : waveColour.brighter(0.16f);
            juce::ColourGradient peakGrad(peakCol.withAlpha(light ? 0.36f : 0.48f), 0.0f, 0.0f,
                                          peakCol.withAlpha(light ? 0.36f : 0.48f), 0.0f, fh, false);
            peakGrad.addColour(0.5, peakCol.withAlpha(light ? 0.20f : 0.28f));
            g.setGradientFill(peakGrad);
            g.fillPath(peakPoly);

            // 2. RMS コア塗り (音の密度・エネルギー芯)
            const juce::Colour rmsCol = light ? waveColour.darker(0.14f) : waveColour.brighter(0.28f);
            juce::ColourGradient rmsGrad(rmsCol.withAlpha(light ? 0.80f : 0.84f), 0.0f, mid - ampScale * 0.5f,
                                         rmsCol.withAlpha(light ? 0.80f : 0.84f), 0.0f, mid + ampScale * 0.5f, false);
            rmsGrad.addColour(0.5, (light ? waveColour.darker(0.20f) : waveColour.brighter(0.42f)).withAlpha(light ? 0.92f : 0.95f));
            g.setGradientFill(rmsGrad);
            g.fillPath(rmsPoly);

            // 3. クリスプ上下輪郭線 (暗背景・明背景ともにくっきり)
            g.setColour(light ? waveColour.darker(0.22f) : waveColour.brighter(0.38f));
            g.strokePath(upperEdge, juce::PathStrokeType(1.25f));
            g.strokePath(lowerEdge, juce::PathStrokeType(1.25f));
        }
    }
    else
    {
        // 極限ズーム時: Catmull-Rom スプライン連続波形 + サンプルドット + 微細エリアフィル
        auto sampleMono = [&](int idx) noexcept -> float {
            const int ci = juce::jlimit(0, numSamples - 1, idx);
            return (numChannels > 1) ? (0.5f * (dataL[ci] + dataR[ci])) : dataL[ci];
        };

        juce::Path curvePath, fillPath;
        bool started = false;
        constexpr int kSubDiv = 6;

        const int sBegin = std::max(0, startSampleIdx - 1);
        const int sEnd   = std::min(numSamples - 1, endSampleIdx + 1);

        for (int s = sBegin; s < sEnd; ++s)
        {
            const float p0 = sampleMono(s - 1);
            const float p1 = sampleMono(s);
            const float p2 = sampleMono(s + 1);
            const float p3 = sampleMono(s + 2);

            for (int k = 0; k < kSubDiv; ++k)
            {
                const float t = static_cast<float>(k) / static_cast<float>(kSubDiv);
                const double sFrac = static_cast<double>(s) + static_cast<double>(t);
                const float sx = getXFromMs(static_cast<float>((sFrac / sampleRate) * 1000.0));
                const float v  = juce::jlimit(-1.08f, 1.08f, evalCatmullRom(p0, p1, p2, p3, t));
                const float sy = mid - v * ampScale;

                if (!started)
                {
                    curvePath.startNewSubPath(sx, sy);
                    fillPath.startNewSubPath(sx, mid);
                    fillPath.lineTo(sx, sy);
                    started = true;
                }
                else
                {
                    curvePath.lineTo(sx, sy);
                    fillPath.lineTo(sx, sy);
                }
            }
        }

        if (started)
        {
            const float lastX = getXFromMs(static_cast<float>((static_cast<double>(sEnd) / sampleRate) * 1000.0));
            const float lastY = mid - juce::jlimit(-1.08f, 1.08f, sampleMono(sEnd)) * ampScale;
            curvePath.lineTo(lastX, lastY);
            fillPath.lineTo(lastX, lastY);
            fillPath.lineTo(lastX, mid);
            fillPath.closeSubPath();

            g.setColour(waveColour.withAlpha(AnatomyColors::isLight ? 0.16f : 0.22f));
            g.fillPath(fillPath);

            g.setColour(waveColour.withAlpha(AnatomyColors::isLight ? 0.22f : 0.34f));
            g.strokePath(curvePath, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setColour(AnatomyColors::emphasisColour(waveColour, 0.24f));
            g.strokePath(curvePath, juce::PathStrokeType(1.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // 離散サンプル点ドット (十分に疎なときのみ描画)
        const float pxPerSample = fw / static_cast<float>(std::max(1, visibleSampleCount));
        if (pxPerSample >= 5.0f)
        {
            for (int s = startSampleIdx; s < endSampleIdx; ++s)
            {
                const float sx = getXFromMs(static_cast<float>((static_cast<double>(s) / sampleRate) * 1000.0));
                const float sy = mid - sampleMono(s) * ampScale;
                if (sx >= -4.0f && sx <= fw + 4.0f)
                {
                    g.setColour(waveColour);
                    g.fillEllipse(sx - 2.2f, sy - 2.2f, 4.4f, 4.4f);
                    g.setColour((AnatomyColors::isLight ? AnatomyColors::scopeBg : juce::Colours::white).withAlpha(0.94f));
                    g.fillEllipse(sx - 0.9f, sy - 0.9f, 1.8f, 1.8f);
                }
            }
        }
    }

    needsWaveformCacheUpdate = false;
}

void WaveformComponent::setZoomFactor(float newZoom)
{
    const juce::ScopedLock sl(renderLock);
    const int numSamples = internalBuffer.getNumSamples();
    if (numSamples <= 0 || sampleRate <= 0.0) return;

    const double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    const double oldVisMs = totalMs / static_cast<double>(zoomLevel);
    const double centerMs = static_cast<double>(viewOffsetMs) + oldVisMs * 0.5;

    zoomLevel = juce::jlimit(zoomMin, zoomMax, newZoom);
    if (zoomLevel <= 1.01f)
    {
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
    }
    else
    {
        const double newVisMs = totalMs / static_cast<double>(zoomLevel);
        viewOffsetMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, totalMs - newVisMs), centerMs - newVisMs * 0.5));
    }
    needsWaveformCacheUpdate = true;
    repaint();
}

void WaveformComponent::resetZoom()
{
    const juce::ScopedLock sl(renderLock);
    zoomLevel = 1.0f;
    viewOffsetMs = 0.0f;
    needsWaveformCacheUpdate = true;
    repaint();
}

void WaveformComponent::fitContent()
{
    const juce::ScopedLock sl(renderLock);
    autoFitToContent();
    repaint();
}

void WaveformComponent::paint(juce::Graphics& g)
{
    const juce::ScopedLock sl(renderLock);

    const auto bounds = getLocalBounds().toFloat();
    const float w = bounds.getWidth();
    const float h = bounds.getHeight();
    const float mid = h * 0.5f;
    const juce::Colour laneAccent = getLaneAccentColour();

    // 1. リセスド・オシロスコープ槽背景 (横線は一切描画しないクリーン表示)
    AnatomyDraw::drawRecessedWell(g, bounds, 5.0f);

    const int numSamples = internalBuffer.getNumSamples();
    const int numChannels = internalBuffer.getNumChannels();
    if (numSamples == 0 || numChannels == 0 || w <= 0.0f || h <= 0.0f || sampleRate <= 0.0)
    {
        AnatomyDraw::drawCornerReticles(g, bounds.reduced(5.0f), laneAccent.withAlpha(0.28f), 6.0f);
        g.setColour(AnatomyColors::textDim.withAlpha(0.55f));
        g.setFont(AnatomyColors::monoFont(expandedMode ? 12.0f : 10.5f, false));
        const juce::String emptyMsg = (laneIndex == 0)
            ? "DROP AUDIO SAMPLE  |  WAV / AIFF / FLAC / MP3"
            : "NO SIGNAL  -  DROP SAMPLE OR BROWSE";
        g.drawText(emptyMsg, getLocalBounds(), juce::Justification::centred, false);

        g.setColour(isSelected ? laneAccent.withAlpha(0.75f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, isSelected ? 1.25f : 1.0f);
        return;
    }

    const double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    const double visibleMs = (zoomLevel > 0.0f) ? totalMs / static_cast<double>(zoomLevel) : totalMs;

    // 2. 動的タイムルーラー (ScopedSaveState でアルファ状態の漏洩を完全防止)
    {
        juce::Graphics::ScopedSaveState rulerState(g);
        const double stepMs = chooseNiceTimeStepMs(visibleMs, w);
        const double firstTickMs = std::ceil(static_cast<double>(viewOffsetMs) / stepMs) * stepMs;
        const float rulerY = (zoomLevel > 1.05f) ? (h - 17.5f) : (h - 11.5f);

        g.setFont(AnatomyColors::monoFont(expandedMode ? 9.0f : 8.0f, false));
        for (double tMs = firstTickMs; tMs <= static_cast<double>(viewOffsetMs) + visibleMs + stepMs * 0.1; tMs += stepMs)
        {
            const float gx = getXFromMs(static_cast<float>(tMs));
            if (gx < 2.0f || gx > w - 2.0f) continue;

            g.setColour(AnatomyColors::text.withAlpha(0.08f));
            g.drawVerticalLine(static_cast<int>(std::round(gx)), 2.0f, h - 2.0f);

            if (gx < w - 38.0f && gx > 24.0f)
            {
                g.setColour(AnatomyColors::textDim.withAlpha(0.56f));
                g.drawText(formatRulerMs(tMs), static_cast<int>(gx) + 2, static_cast<int>(rulerY), 48, 10,
                           juce::Justification::centredLeft, false);
            }
        }
    }

    // 4. HiDPI 物理ピクセル解像度波形キャッシュ描画
    const float scaleFactor = juce::jlimit(1.0f, 3.0f, static_cast<float>(g.getInternalContext().getPhysicalPixelScaleFactor()));
    const int expectedPhysW = std::max(1, static_cast<int>(std::round(w * scaleFactor)));
    const int expectedPhysH = std::max(1, static_cast<int>(std::round(h * scaleFactor)));

    if (needsWaveformCacheUpdate || cachedWaveformImage.isNull()
        || cachedWaveformImage.getWidth() != expectedPhysW
        || cachedWaveformImage.getHeight() != expectedPhysH
        || std::abs(cachedScaleFactor - scaleFactor) > 0.05f)
    {
        renderWaveformCache(scaleFactor);
    }

    if (!cachedWaveformImage.isNull())
    {
        // Direct2D では drawImage が fillType のアルファ値を乗算するため必ず 1.0 にリセット
        g.setOpacity(1.0f);
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(cachedWaveformImage, bounds, juce::RectanglePlacement::stretchToFit);
    }

    // 5. Start / End トリミングマスク & フェードカーブ描画
    if (endOffsetMs > 0.0f)
    {
        const float startX = getXFromMs(startOffsetMs);
        const float endX = getXFromMs(endOffsetMs);
        const float drawEndX = std::min(w - 2.0f, endX);

        // 範囲外トリムマスク (ライト/ダーク両対応)
        g.setColour(AnatomyColors::isLight ? AnatomyColors::bg.darker(0.32f).withAlpha(0.46f)
                                           : juce::Colours::black.withAlpha(0.62f));
        if (startX > 0.0f) g.fillRect(0.0f, 0.0f, std::min(w, startX), h);
        if (endX < w)      g.fillRect(std::max(0.0f, endX), 0.0f, w - std::max(0.0f, endX), h);

        // ── FadeIn 描画 ──
        if (fadeInMs > 0.1f)
        {
            const float fInEndX = getXFromMs(startOffsetMs + fadeInMs);
            const float fInStartX = std::max(0.0f, startX);
            const float fInW = fInEndX - fInStartX;
            const float denomIn = fInEndX - startX;

            if (fInW > 1.0f && denomIn > 0.5f)
            {
                juce::Path fadeArea, fadeLine;
                fadeArea.startNewSubPath(fInStartX, 0.0f);
                fadeLine.startNewSubPath(fInStartX, h);
                for (float fx = fInStartX; fx <= fInEndX; fx += 2.0f)
                {
                    const float prog = juce::jlimit(0.0f, 1.0f, (fx - startX) / denomIn);
                    const float gain = calculateFadeGain(prog, fadeInTension);
                    fadeArea.lineTo(fx, h * (1.0f - gain));
                    fadeLine.lineTo(fx, h - gain * (h - 4.0f));
                }
                fadeArea.lineTo(fInEndX, 0.0f);
                fadeArea.closeSubPath();

                g.setColour(AnatomyColors::peach.withAlpha(0.16f));
                g.fillPath(fadeArea);

                g.setColour(AnatomyColors::peach.withAlpha(0.92f));
                g.strokePath(fadeLine, juce::PathStrokeType(1.5f));

                // テンションハンドル
                const float midX = (fInStartX + fInEndX) * 0.5f;
                const float midY = h - calculateFadeGain(0.5f, fadeInTension) * (h - 4.0f);
                g.setColour(AnatomyColors::scopeBg);
                g.fillEllipse(midX - 4.0f, midY - 4.0f, 8.0f, 8.0f);
                g.setColour(AnatomyColors::peach);
                g.drawEllipse(midX - 3.5f, midY - 3.5f, 7.0f, 7.0f, 1.4f);
                g.fillEllipse(midX - 1.5f, midY - 1.5f, 3.0f, 3.0f);

                // FadeIn 長さハンドル
                g.setColour(AnatomyColors::scopeBg);
                g.fillEllipse(fInEndX - 5.0f, mid - 5.0f, 10.0f, 10.0f);
                g.setColour(AnatomyColors::peach);
                g.drawEllipse(fInEndX - 4.2f, mid - 4.2f, 8.4f, 8.4f, 1.5f);
                g.setColour(AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white);
                g.fillEllipse(fInEndX - 1.8f, mid - 1.8f, 3.6f, 3.6f);
            }
        }
        else if (startX >= 0.0f && startX <= w)
        {
            g.setColour(AnatomyColors::scopeBg);
            g.fillEllipse(startX + 1.5f, mid - 4.8f, 9.6f, 9.6f);
            g.setColour(AnatomyColors::peach.withAlpha(0.85f));
            g.drawEllipse(startX + 2.3f, mid - 4.0f, 8.0f, 8.0f, 1.3f);
            g.setColour(AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white);
            g.fillEllipse(startX + 4.8f, mid - 1.5f, 3.0f, 3.0f);
        }

        // ── FadeOut 描画 ──
        if (fadeOutMs > 0.1f)
        {
            const float fOutStartX = getXFromMs(endOffsetMs - fadeOutMs);
            const float fOutEndX = std::min(w, endX);
            const float fOutW = fOutEndX - fOutStartX;
            const float denomOut = endX - fOutStartX;

            if (fOutW > 1.0f && denomOut > 0.5f)
            {
                juce::Path fadeArea, fadeLine;
                fadeArea.startNewSubPath(fOutStartX, 0.0f);
                fadeLine.startNewSubPath(fOutStartX, 4.0f);
                for (float fx = fOutStartX; fx <= fOutEndX; fx += 2.0f)
                {
                    const float prog = juce::jlimit(0.0f, 1.0f, (endX - fx) / denomOut);
                    const float gain = calculateFadeGain(prog, fadeOutTension);
                    fadeArea.lineTo(fx, h * (1.0f - gain));
                    fadeLine.lineTo(fx, h - gain * (h - 4.0f));
                }
                fadeArea.lineTo(fOutEndX, 0.0f);
                fadeArea.closeSubPath();

                g.setColour(AnatomyColors::rose.withAlpha(0.16f));
                g.fillPath(fadeArea);

                g.setColour(AnatomyColors::rose.withAlpha(0.92f));
                g.strokePath(fadeLine, juce::PathStrokeType(1.5f));

                const float midX = (fOutStartX + fOutEndX) * 0.5f;
                const float midY = h - calculateFadeGain(0.5f, fadeOutTension) * (h - 4.0f);
                g.setColour(AnatomyColors::scopeBg);
                g.fillEllipse(midX - 4.0f, midY - 4.0f, 8.0f, 8.0f);
                g.setColour(AnatomyColors::rose);
                g.drawEllipse(midX - 3.5f, midY - 3.5f, 7.0f, 7.0f, 1.4f);
                g.fillEllipse(midX - 1.5f, midY - 1.5f, 3.0f, 3.0f);

                g.setColour(AnatomyColors::scopeBg);
                g.fillEllipse(fOutStartX - 5.0f, mid - 5.0f, 10.0f, 10.0f);
                g.setColour(AnatomyColors::rose);
                g.drawEllipse(fOutStartX - 4.2f, mid - 4.2f, 8.4f, 8.4f, 1.5f);
                g.setColour(AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white);
                g.fillEllipse(fOutStartX - 1.8f, mid - 1.8f, 3.6f, 3.6f);
            }
        }
        else if (drawEndX >= 0.0f && drawEndX <= w)
        {
            g.setColour(AnatomyColors::scopeBg);
            g.fillEllipse(drawEndX - 11.1f, mid - 4.8f, 9.6f, 9.6f);
            g.setColour(AnatomyColors::rose.withAlpha(0.85f));
            g.drawEllipse(drawEndX - 10.3f, mid - 4.0f, 8.0f, 8.0f, 1.3f);
            g.setColour(AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white);
            g.fillEllipse(drawEndX - 7.8f, mid - 1.5f, 3.0f, 3.0f);
        }

        // ── START マーカー ──
        const juce::Colour markerInk = AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white;
        const juce::Colour markerOutline = AnatomyColors::isLight ? AnatomyColors::scopeBg.withAlpha(0.85f) : juce::Colours::black.withAlpha(0.65f);
        if (startX >= -5.0f && startX <= w + 5.0f)
        {
            const bool activeDrag = (currentDragMode == DragMode::StartMarker);
            g.setColour(activeDrag ? laneAccent : markerInk.withAlpha(0.76f));
            g.drawLine(startX, 11.0f, startX, h, activeDrag ? 1.5f : 1.0f);

            juce::Path tri;
            tri.startNewSubPath(startX, 1.0f);
            tri.lineTo(startX + 9.5f, 6.0f);
            tri.lineTo(startX, 11.0f);
            tri.closeSubPath();

            g.setColour(markerOutline);
            g.strokePath(tri, juce::PathStrokeType(2.2f));
            g.setColour(activeDrag ? laneAccent : markerInk);
            g.fillPath(tri);

            if (isSnappedToZeroCrossing && activeDrag)
            {
                g.setColour(AnatomyColors::mint);
                g.drawEllipse(startX - 5.0f, mid - 5.0f, 10.0f, 10.0f, 1.5f);
            }
        }

        // ── END マーカー ──
        if (drawEndX >= -5.0f && drawEndX <= w + 5.0f)
        {
            const bool activeDrag = (currentDragMode == DragMode::EndMarker);
            g.setColour(activeDrag ? laneAccent : markerInk.withAlpha(0.76f));
            g.drawLine(drawEndX, 11.0f, drawEndX, h, activeDrag ? 1.5f : 1.0f);

            juce::Path tri;
            tri.startNewSubPath(drawEndX, 1.0f);
            tri.lineTo(drawEndX - 9.5f, 6.0f);
            tri.lineTo(drawEndX, 11.0f);
            tri.closeSubPath();

            g.setColour(markerOutline);
            g.strokePath(tri, juce::PathStrokeType(2.2f));
            g.setColour(activeDrag ? laneAccent : markerInk);
            g.fillPath(tri);

            if (isSnappedToZeroCrossing && activeDrag)
            {
                g.setColour(AnatomyColors::mint);
                g.drawEllipse(drawEndX - 5.0f, mid - 5.0f, 10.0f, 10.0f, 1.5f);
            }
        }
    }

    // 5.5 Phase 4: Sampler Crossfade Loop マーカー (完全一致 ms 座標 + 等電力 cos/sin クロスフェード描画 + ドラッグ対応)
    if (isLoopOverlayActive())
    {
        double refTotalMs = 0.0, lsMs = 0.0, leMs = 0.0, xfMs = 0.0;
        if (processor->getSamplerLoopBoundsMs(refTotalMs, lsMs, leMs, xfMs))
        {
            const float lx0 = getXFromMs(static_cast<float>(lsMs));
            const float lx1 = getXFromMs(static_cast<float>(leMs));
            const float xfW = std::max(0.0f, lx1 - getXFromMs(static_cast<float>(std::max(lsMs, leMs - xfMs))));
            const float visL = std::max(0.0f, lx0);
            const float visR = std::min(w, lx1);

            const juce::Colour lpCol = AnatomyColors::sage;
            const juce::Colour xfCol = AnatomyColors::accentFull;

            if (visR > visL)
            {
                // ループ本体ハイライト
                g.setColour(lpCol.withAlpha(AnatomyColors::isLight ? 0.13f : 0.16f));
                g.fillRect(visL, 1.0f, visR - visL, h - 2.0f);

                // LS 側のクロスフェード読込元ゴースト帯 [LS .. LS + xfW]
                if (xfW > 2.0f)
                {
                    const float srcL = std::max(0.0f, lx0);
                    const float srcR = std::min(w, lx0 + xfW);
                    if (srcR > srcL)
                    {
                        g.setColour(xfCol.withAlpha(AnatomyColors::isLight ? 0.10f : 0.14f));
                        g.fillRect(srcL, 1.0f, srcR - srcL, h - 2.0f);
                        g.setColour(xfCol.withAlpha(0.55f));
                        const float srcDash[2] = { 2.0f, 2.0f };
                        g.drawDashedLine(juce::Line<float>(srcR, 14.0f, srcR, h - 2.0f), srcDash, 2, 0.9f);
                    }
                    // 上端のコネクタライン (LS+xf -> LE-xf へブレンドされることを視覚表示)
                    if (lx0 + xfW < lx1 - xfW)
                    {
                        g.setColour(xfCol.withAlpha(0.40f));
                        const float connDash[2] = { 3.0f, 3.0f };
                        g.drawDashedLine(juce::Line<float>(lx0 + xfW * 0.5f, 15.0f, lx1 - xfW * 0.5f, 15.0f), connDash, 2, 0.9f);
                    }
                }

                // LE 側の等電力 cos/sin クロスフェード領域 [LE - xfW .. LE]
                if (xfW > 2.0f)
                {
                    const float xfStartX = std::max(visL, lx1 - xfW);
                    const float curveTop = 18.0f;
                    const float curveBtm = h - 4.0f;
                    const float curveH   = std::max(12.0f, curveBtm - curveTop);

                    juce::Path outFill, outCurve, inCurve;
                    outFill.startNewSubPath(xfStartX, curveBtm);
                    constexpr int kSeg = 20;
                    for (int i = 0; i <= kSeg; ++i)
                    {
                        const float t = static_cast<float>(i) / static_cast<float>(kSeg);
                        const float px = xfStartX + (lx1 - xfStartX) * t;
                        const float gOut = std::cos(t * juce::MathConstants<float>::halfPi);
                        const float gIn  = std::sin(t * juce::MathConstants<float>::halfPi);
                        const float yOut = curveBtm - gOut * curveH;
                        const float yIn  = curveBtm - gIn  * curveH;
                        outFill.lineTo(px, yOut);
                        if (i == 0)
                        {
                            outCurve.startNewSubPath(px, yOut);
                            inCurve.startNewSubPath(px, yIn);
                        }
                        else
                        {
                            outCurve.lineTo(px, yOut);
                            inCurve.lineTo(px, yIn);
                        }
                    }
                    outFill.lineTo(lx1, curveBtm);
                    outFill.closeSubPath();

                    g.setColour(xfCol.withAlpha(AnatomyColors::isLight ? 0.14f : 0.18f));
                    g.fillPath(outFill);

                    g.setColour(xfCol.withAlpha(0.95f));
                    g.strokePath(outCurve, juce::PathStrokeType(1.5f));

                    g.setColour(lpCol.withAlpha(0.88f));
                    const float inDash[2] = { 3.0f, 2.0f };
                    juce::Path dashedIn;
                    juce::PathStrokeType(1.3f).createDashedStroke(dashedIn, inCurve, inDash, 2);
                    g.fillPath(dashedIn);

                    // クロスフェード幅ラベル
                    if (xfW >= 26.0f && xfStartX >= 0.0f && lx1 <= w)
                    {
                        const juce::String xfTxt = "XF " + ((xfMs >= 10.0) ? juce::String(juce::roundToInt(xfMs)) : juce::String(xfMs, 1)) + "ms";
                        const int tw = 44;
                        const float tx = juce::jlimit(2.0f, w - tw - 2.0f, xfStartX + (lx1 - xfStartX - tw) * 0.5f);
                        g.setColour(AnatomyColors::scopeBg.withAlpha(0.82f));
                        g.fillRoundedRectangle(tx, curveBtm - 15.0f, static_cast<float>(tw), 12.0f, 2.5f);
                        g.setFont(AnatomyColors::monoFont(7.2f, true));
                        g.setColour(AnatomyColors::emphasisColour(xfCol, 0.16f));
                        g.drawText(xfTxt, static_cast<int>(tx), static_cast<int>(curveBtm - 15.0f), tw, 12, juce::Justification::centred, false);
                    }
                }
            }

            // XF ドラッグハンドル (ドット)
            const float xfHandleX = juce::jlimit(0.0f, w, lx1 - xfW);
            const float xfHandleY = 22.0f;
            if (lx1 >= 0.0f && lx1 <= w)
            {
                const bool xfActive = (currentDragMode == DragMode::LoopXfadeHandle);
                g.setColour(AnatomyColors::scopeBg);
                g.fillEllipse(xfHandleX - 5.0f, xfHandleY - 5.0f, 10.0f, 10.0f);
                g.setColour(xfActive ? xfCol.brighter(0.25f) : xfCol);
                g.fillEllipse(xfHandleX - 3.6f, xfHandleY - 3.6f, 7.2f, 7.2f);
                g.setColour(AnatomyColors::contrastTextFor(xfCol));
                g.drawEllipse(xfHandleX - 3.6f, xfHandleY - 3.6f, 7.2f, 7.2f, 0.8f);
            }

            const float dash[2] = { 3.0f, 2.5f };
            const bool lsActive = (currentDragMode == DragMode::LoopStartMarker);
            const bool leActive = (currentDragMode == DragMode::LoopEndMarker);
            if (lx0 >= -2.0f && lx0 <= w + 2.0f)
            {
                g.setColour(lsActive ? lpCol.brighter(0.20f) : lpCol.withAlpha(0.95f));
                g.drawDashedLine(juce::Line<float>(lx0, 1.0f, lx0, h - 1.0f), dash, 2, lsActive ? 1.8f : 1.3f);
                const float pillX = juce::jlimit(0.0f, w - 18.0f, lx0 + 1.0f);
                g.fillRoundedRectangle(pillX, 2.0f, 18.0f, 12.0f, 2.5f);
                g.setFont(AnatomyColors::monoFont(7.6f, true));
                g.setColour(AnatomyColors::contrastTextFor(lpCol));
                g.drawText("LS", static_cast<int>(pillX), 2, 18, 12, juce::Justification::centred, false);
            }
            if (lx1 >= -2.0f && lx1 <= w + 2.0f)
            {
                g.setColour(leActive ? lpCol.brighter(0.20f) : lpCol.withAlpha(0.95f));
                g.drawDashedLine(juce::Line<float>(lx1, 1.0f, lx1, h - 1.0f), dash, 2, leActive ? 1.8f : 1.3f);
                const float pillX = juce::jlimit(0.0f, w - 18.0f, lx1 - 19.0f);
                g.fillRoundedRectangle(pillX, 2.0f, 18.0f, 12.0f, 2.5f);
                g.setFont(AnatomyColors::monoFont(7.6f, true));
                g.setColour(AnatomyColors::contrastTextFor(lpCol));
                g.drawText("LE", static_cast<int>(pillX), 2, 18, 12, juce::Justification::centred, false);
            }
        }
    }

    // 6. リアルタイム・プレイヘッドレーザー (6B)
    if (playheadMs >= 0.0f)
    {
        const float px = getXFromMs(playheadMs);
        if (px >= -2.0f && px <= w + 2.0f)
        {
            // 左向きレーザー残像グラデーション
            const float trailW = 14.0f;
            juce::ColourGradient trail(laneAccent.withAlpha(0.0f), px - trailW, 0.0f,
                                       laneAccent.withAlpha(0.32f), px, 0.0f, false);
            g.setGradientFill(trail);
            g.fillRect(px - trailW, 1.0f, trailW, h - 2.0f);

            // コアレーザー線
            g.setColour((AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white).withAlpha(0.95f));
            g.drawLine(px, 1.0f, px, h - 1.0f, 1.4f);

            // 上端マーカー
            g.setColour(laneAccent);
            g.fillEllipse(px - 2.5f, 2.0f, 5.0f, 5.0f);
        }
    }

    // 7. ホバー極細クロスヘア (非ドラッグ時)
    if (currentDragMode == DragMode::None && hoverMouseX >= 2.0f && hoverMouseX <= w - 2.0f)
    {
        g.setColour(AnatomyColors::text.withAlpha(0.18f));
        const float dash[2] = { 2.0f, 3.0f };
        g.drawDashedLine(juce::Line<float>(hoverMouseX, 2.0f, hoverMouseX, h - 2.0f), dash, 2, 0.8f);
    }

    // 8. 拡大時の最下部スクロールバー
    if (zoomLevel > 1.05f)
    {
        const float sbH = 4.5f;
        const float sbY = h - sbH - 1.5f;
        g.setColour(AnatomyColors::knobTrack.withAlpha(0.55f));
        g.fillRoundedRectangle(3.0f, sbY, w - 6.0f, sbH, 2.0f);

        float thumbW = std::max(18.0f, static_cast<float>((visibleMs / totalMs) * (w - 6.0f)));
        float thumbX = 3.0f + static_cast<float>((viewOffsetMs / totalMs) * (w - 6.0f));
        thumbX = juce::jlimit(3.0f, w - 3.0f - thumbW, thumbX);

        g.setColour(laneAccent.withAlpha(currentDragMode == DragMode::ScrollBarThumb ? 0.95f : 0.72f));
        g.fillRoundedRectangle(thumbX, sbY, thumbW, sbH, 2.0f);
    }

    // 9. テレメトリ HUD (ドラッグ時は精密オーバーレイ、通常時は右上マイクロバッジ)
    if (currentDragMode == DragMode::StartMarker || currentDragMode == DragMode::EndMarker
        || currentDragMode == DragMode::FadeInHandle || currentDragMode == DragMode::FadeOutHandle
        || currentDragMode == DragMode::FadeInTension || currentDragMode == DragMode::FadeOutTension
        || currentDragMode == DragMode::LoopStartMarker || currentDragMode == DragMode::LoopEndMarker
        || currentDragMode == DragMode::LoopXfadeHandle)
    {
        juce::String hudText;
        if (currentDragMode == DragMode::LoopStartMarker || currentDragMode == DragMode::LoopEndMarker
            || currentDragMode == DragMode::LoopXfadeHandle)
        {
            double refMs = 0.0, lsMs = 0.0, leMs = 0.0, xfMs = 0.0;
            if (processor != nullptr && processor->getSamplerLoopBoundsMs(refMs, lsMs, leMs, xfMs))
            {
                const double lpLen = std::max(0.0, leMs - lsMs);
                const int xfPct = juce::roundToInt(processor->getSamplerLoopXfade() * 100.0f);
                hudText = "LOOP " + juce::String(lsMs, 1) + "ms .. " + juce::String(leMs, 1) + "ms"
                        + "  (" + juce::String(lpLen, 1) + "ms)  XF " + juce::String(xfMs, 1) + "ms ("
                        + juce::String(xfPct) + "%)";
            }
        }
        else if (currentDragMode == DragMode::StartMarker || currentDragMode == DragMode::EndMarker)
        {
            const float selLen = std::max(0.0f, endOffsetMs - startOffsetMs);
            hudText = "IN " + juce::String(startOffsetMs, 1) + "ms  OUT " + juce::String(endOffsetMs, 1)
                    + "ms  LEN " + juce::String(selLen, 1) + "ms";
            if (currentDragMode == DragMode::StartMarker && dragAnchorFadeInActive)
                hudText += "  FI " + juce::String(fadeInMs, 1) + "ms";
            else if (currentDragMode == DragMode::EndMarker && dragAnchorFadeOutActive)
                hudText += "  FO " + juce::String(fadeOutMs, 1) + "ms";
            if (isSnappedToZeroCrossing)
                hudText += "  [ZC]";
        }
        else if (currentDragMode == DragMode::FadeInHandle || currentDragMode == DragMode::FadeInTension)
        {
            hudText = "FADE IN " + juce::String(fadeInMs, 1) + "ms  CRV "
                    + (fadeInTension >= 0.0f ? "+" : "") + juce::String(fadeInTension, 2);
        }
        else
        {
            hudText = "FADE OUT " + juce::String(fadeOutMs, 1) + "ms  CRV "
                    + (fadeOutTension >= 0.0f ? "+" : "") + juce::String(fadeOutTension, 2);
        }

        const float pillW = std::min(w - 16.0f, 330.0f);
        const juce::Rectangle<float> pill((w - pillW) * 0.5f, 4.0f, pillW, 17.0f);
        g.setColour(AnatomyColors::scopeBg.withAlpha(0.92f));
        g.fillRoundedRectangle(pill, 3.5f);
        g.setColour(laneAccent.withAlpha(0.75f));
        g.drawRoundedRectangle(pill, 3.5f, 1.0f);

        g.setFont(AnatomyColors::monoFont(8.8f, true));
        g.setColour(AnatomyColors::text);
        g.drawFittedText(hudText, pill.toNearestInt().reduced(4, 0), juce::Justification::centred, 1);
    }
    else
    {
        // 通常時右上マイクロテレメトリ (PEAK dBFS & 長さ / ズーム倍率)
        const juce::String pkStr = (cachedPeakDbfs <= -90.0f)
            ? "-inf"
            : ((cachedPeakDbfs > 0.0f ? "+" : "") + juce::String(cachedPeakDbfs, 1) + "dB");
        const juce::String lenStr = (totalMs >= 1000.0)
            ? (juce::String(totalMs * 0.001, 2) + "s")
            : (juce::String(static_cast<int>(std::round(totalMs))) + "ms");
        juce::String badge = "PK " + pkStr + "  " + lenStr;
        if (zoomLevel > 1.05f)
            badge += "  x" + ((zoomLevel >= 10.0f) ? juce::String(juce::roundToInt(zoomLevel))
                                                   : juce::String(zoomLevel, 1));

        const int bw = std::min(static_cast<int>(w) - 18, 148);
        const juce::Rectangle<float> pill(w - static_cast<float>(bw) - 5.0f, 4.0f, static_cast<float>(bw), 14.0f);
        g.setColour(AnatomyColors::scopeBg.withAlpha(0.74f));
        g.fillRoundedRectangle(pill, 3.0f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(pill, 3.0f, 0.7f);

        g.setFont(AnatomyColors::monoFont(8.0f, false));
        g.setColour(cachedPeakDbfs > -0.1f ? AnatomyColors::rose : AnatomyColors::emphasisColour(AnatomyColors::textDim, 0.16f));
        g.drawFittedText(badge, pill.toNearestInt().reduced(4, 0), juce::Justification::centredRight, 1);
    }

    // 10. 外枠境界線
    g.setColour(isSelected ? laneAccent.withAlpha(0.78f) : AnatomyColors::panelLine);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, isSelected ? 1.25f : 1.0f);
}

void WaveformComponent::resized()
{
    needsWaveformCacheUpdate = true;
}

void WaveformComponent::mouseExit(const juce::MouseEvent&)
{
    if (hoverMouseX >= 0.0f)
    {
        hoverMouseX = -1.0f;
        repaint();
    }
}

void WaveformComponent::mouseDown(const juce::MouseEvent& e)
{
    pointerDownPos = e.position;
    pointerDownOnEmptyArea = false;
    dragAnchorFadeInActive = false;
    dragAnchorFadeOutActive = false;

    if (onFocusClicked)
        onFocusClicked();

    if (internalBuffer.getNumSamples() == 0) return;

    if (endOffsetMs <= 0.0f && sampleRate > 0.0 && internalBuffer.getNumSamples() > 0)
        endOffsetMs = static_cast<float>((static_cast<double>(internalBuffer.getNumSamples()) / sampleRate) * 1000.0);

    // 右クリック: ズーム & スクロール一発リセット
    if (e.mods.isRightButtonDown())
    {
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
        needsWaveformCacheUpdate = true;
        repaint();
        return;
    }

    // 最下部スクロールバーのクリック判定
    if (zoomLevel > 1.05f && e.y >= getHeight() - 8)
    {
        const int numSamples = internalBuffer.getNumSamples();
        double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
        double visibleMs = totalMs / static_cast<double>(zoomLevel);
        float thumbW = std::max(18.0f, static_cast<float>((visibleMs / totalMs) * (getWidth() - 6.0f)));
        float thumbX = 3.0f + static_cast<float>((viewOffsetMs / totalMs) * (getWidth() - 6.0f));

        if (e.x >= thumbX && e.x <= thumbX + thumbW)
        {
            currentDragMode = DragMode::ScrollBarThumb;
            dragStartPos = e.position;
            scrollThumbDragStartOffset = viewOffsetMs;
        }
        else
        {
            float ratio = (static_cast<float>(e.x) - thumbW * 0.5f) / static_cast<float>(getWidth());
            viewOffsetMs = static_cast<float>(juce::jlimit(0.0, totalMs - visibleMs, ratio * totalMs));
            currentDragMode = DragMode::ScrollBarThumb;
            dragStartPos = e.position;
            scrollThumbDragStartOffset = viewOffsetMs;
            needsWaveformCacheUpdate = true;
            repaint();
        }
        return;
    }

    // 中ボタン / Alt ドラッグでスクロール
    if (e.mods.isMiddleButtonDown() || e.mods.isAltDown())
    {
        currentDragMode = DragMode::ScrollWaveform;
        dragStartPos = e.position;
        dragStartViewOffsetMs = viewOffsetMs;
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        return;
    }

    if (endOffsetMs > 0.0f)
    {
        float mx = static_cast<float>(e.x);
        float my = static_cast<float>(e.y);
        float w = static_cast<float>(getWidth());
        float h = static_cast<float>(getHeight());
        float midY = h * 0.5f;

        float startX = getXFromMs(startOffsetMs);
        float endX = getXFromMs(endOffsetMs);
        float drawEndX = std::min(w - 2.0f, endX);

        auto startEndMarkerDrag = [&]()
        {
            currentDragMode = DragMode::EndMarker;
            float actualStartMs = endOffsetMs;
            if (endX >= static_cast<float>(getWidth() - 3))
                actualStartMs = getMsFromX(drawEndX);
            dragStartParamMs = actualStartMs;
            dragStartMouseXf = e.position.x;
            dragStartFadeInMs = fadeInMs;
            dragStartFadeOutMs = fadeOutMs;
            // MITOSIS 準拠: End 移動時は FadeOut 開始位置を絶対時間上にアンカー固定 (FullMix含む全レーン対応)
            if (fadeOutMs > 0.05f)
            {
                dragAnchorFadeOutActive = true;
                dragAnchorFadeOutStartMs = static_cast<double>(endOffsetMs) - static_cast<double>(fadeOutMs);
            }
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        };

        auto startStartMarkerDrag = [&]()
        {
            currentDragMode = DragMode::StartMarker;
            dragStartParamMs = startOffsetMs;
            dragStartMouseXf = e.position.x;
            dragStartFadeInMs = fadeInMs;
            dragStartFadeOutMs = fadeOutMs;
            // MITOSIS 準拠: Start 移動時は FadeIn 終了位置を絶対時間上にアンカー固定 (FullMix含む全レーン対応)
            if (fadeInMs > 0.05f)
            {
                dragAnchorFadeInActive = true;
                dragAnchorFadeInEndMs = static_cast<double>(startOffsetMs) + static_cast<double>(fadeInMs);
            }
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        };

        // 0. Sampler Crossfade Loop マーカー / XF ハンドル直接ドラッグ判定 (最優先)
        if (isLoopOverlayActive())
        {
            double refTotalMs = 0.0, lsMs = 0.0, leMs = 0.0, xfMs = 0.0;
            if (processor->getSamplerLoopBoundsMs(refTotalMs, lsMs, leMs, xfMs))
            {
                const float lx0 = getXFromMs(static_cast<float>(lsMs));
                const float lx1 = getXFromMs(static_cast<float>(leMs));
                const float xfW = std::max(0.0f, lx1 - getXFromMs(static_cast<float>(std::max(lsMs, leMs - xfMs))));
                const float xfHandleX = juce::jlimit(0.0f, w, lx1 - xfW);

                const bool hitXf = (std::abs(mx - xfHandleX) <= 8.0f && std::abs(my - 22.0f) <= 8.0f);
                const float lsPillX = juce::jlimit(0.0f, w - 18.0f, lx0 + 1.0f);
                const float lePillX = juce::jlimit(0.0f, w - 18.0f, lx1 - 19.0f);
                const bool hitLs = (my <= 16.0f && mx >= lsPillX - 2.0f && mx <= lsPillX + 20.0f) || (std::abs(mx - lx0) <= 6.0f);
                const bool hitLe = (my <= 16.0f && mx >= lePillX - 2.0f && mx <= lePillX + 20.0f) || (std::abs(mx - lx1) <= 6.0f);

                if (hitXf)
                {
                    currentDragMode = DragMode::LoopXfadeHandle;
                    dragLoopRefTotalMs = refTotalMs; dragLoopLsMs = lsMs; dragLoopLeMs = leMs; dragLoopXfMs = xfMs;
                    dragStartMouseXf = e.position.x;
                    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                    return;
                }
                if (hitLs && hitLe)
                {
                    currentDragMode = (std::abs(mx - lx0) <= std::abs(mx - lx1)) ? DragMode::LoopStartMarker : DragMode::LoopEndMarker;
                    dragLoopRefTotalMs = refTotalMs; dragLoopLsMs = lsMs; dragLoopLeMs = leMs; dragLoopXfMs = xfMs;
                    dragStartMouseXf = e.position.x;
                    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                    return;
                }
                if (hitLs)
                {
                    currentDragMode = DragMode::LoopStartMarker;
                    dragLoopRefTotalMs = refTotalMs; dragLoopLsMs = lsMs; dragLoopLeMs = leMs; dragLoopXfMs = xfMs;
                    dragStartMouseXf = e.position.x;
                    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                    return;
                }
                if (hitLe)
                {
                    currentDragMode = DragMode::LoopEndMarker;
                    dragLoopRefTotalMs = refTotalMs; dragLoopLsMs = lsMs; dragLoopLeMs = leMs; dragLoopXfMs = xfMs;
                    dragStartMouseXf = e.position.x;
                    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                    return;
                }
            }
        }

        // 1. 上部 ▶ / ◀ 三角形マーカー判定
        if (my <= 18.0f)
        {
            bool inStartTri = (mx >= startX - 6.0f && mx <= startX + 16.0f);
            bool inEndTri   = (mx >= drawEndX - 16.0f && mx <= drawEndX + 8.0f);
            if (inStartTri && inEndTri)
            {
                if (std::abs(mx - startX) <= std::abs(mx - drawEndX)) startStartMarkerDrag();
                else                                                   startEndMarkerDrag();
                return;
            }
            if (inStartTri) { startStartMarkerDrag(); return; }
            if (inEndTri)   { startEndMarkerDrag(); return; }
        }

        // 2. テンションハンドル判定
        if (fadeInMs > 0.5f)
        {
            float fInStartX = std::max(0.0f, startX);
            float fInEndX = getXFromMs(startOffsetMs + fadeInMs);
            float fMidX = (fInStartX + fInEndX) * 0.5f;
            float fMidY = h - calculateFadeGain(0.5f, fadeInTension) * (h - 4.0f);
            if (std::abs(mx - fMidX) <= 10.0f && std::abs(my - fMidY) <= 10.0f)
            {
                currentDragMode = DragMode::FadeInTension;
                dragStartPos = e.position;
                dragStartTension = fadeInTension;
                setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
                return;
            }
        }
        if (fadeOutMs > 0.5f)
        {
            float fOutStartX = getXFromMs(endOffsetMs - fadeOutMs);
            float fOutEndX = std::min(w, endX);
            float fMidX = (fOutStartX + fOutEndX) * 0.5f;
            float fMidY = h - calculateFadeGain(0.5f, fadeOutTension) * (h - 4.0f);
            if (std::abs(mx - fMidX) <= 10.0f && std::abs(my - fMidY) <= 10.0f)
            {
                currentDragMode = DragMode::FadeOutTension;
                dragStartPos = e.position;
                dragStartTension = fadeOutTension;
                setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
                return;
            }
        }

        // 3. FadeIn / FadeOut 長さ調整ハンドル
        if (std::abs(my - midY) <= 16.0f)
        {
            float fInHandleX  = (fadeInMs > 0.1f) ? getXFromMs(startOffsetMs + fadeInMs) : (startX + 6.5f);
            float fOutHandleX = (fadeOutMs > 0.1f) ? getXFromMs(endOffsetMs - fadeOutMs) : (drawEndX - 6.5f);

            float distInHandle  = std::abs(mx - fInHandleX);
            float distOutHandle = std::abs(mx - fOutHandleX);
            bool nearInHandle  = (distInHandle <= 12.0f);
            bool nearOutHandle = (distOutHandle <= 12.0f);

            if (nearInHandle && (!nearOutHandle || distInHandle <= distOutHandle))
            {
                currentDragMode = DragMode::FadeInHandle;
                dragStartParamMs = fadeInMs;
                dragStartMouseXf = e.position.x;
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
            if (nearOutHandle)
            {
                currentDragMode = DragMode::FadeOutHandle;
                dragStartParamMs = fadeOutMs;
                dragStartMouseXf = e.position.x;
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }

        // 4. 縦線マーカー判定
        float distStart = std::abs(mx - startX);
        float distEnd   = std::abs(mx - drawEndX);
        bool nearStart  = (distStart <= 8.0f);
        bool nearEnd    = (distEnd <= 10.0f || (mx >= static_cast<float>(getWidth() - 16) && endX >= static_cast<float>(getWidth() - 4)));

        if (nearStart && (!nearEnd || distStart <= distEnd)) { startStartMarkerDrag(); return; }
        if (nearEnd)                                         { startEndMarkerDrag(); return; }
    }

    // マーカー・ハンドル外の通常クリックは「ドラッグ距離が小さければ拡大ビューを開く」候補
    pointerDownOnEmptyArea = true;

    if (zoomLevel > 1.01f)
    {
        currentDragMode = DragMode::ScrollWaveform;
        dragStartPos = e.position;
        dragStartViewOffsetMs = viewOffsetMs;
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    }
}

void WaveformComponent::mouseDrag(const juce::MouseEvent& e)
{
    const int numSamples = internalBuffer.getNumSamples();
    if (numSamples == 0 || sampleRate <= 0.0) return;

    double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;
    double visibleMs = totalMs / static_cast<double>(zoomLevel);
    double msPerPixel = visibleMs / static_cast<double>(std::max(1, getWidth()));

    bool shouldSnap = snapEnabled && !e.mods.isShiftDown();

    switch (currentDragMode)
    {
    case DragMode::StartMarker:
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        double deltaMs = static_cast<double>(e.position.x - dragStartMouseXf) * msPerPixel;
        double minMarginMs = (1.0 / sampleRate) * 1000.0;
        double maxAllowedMs = std::max(0.0, static_cast<double>(endOffsetMs) - minMarginMs);
        double targetMs = juce::jlimit(0.0, maxAllowedMs, dragStartParamMs + deltaMs);

        if (shouldSnap)
        {
            targetMs = static_cast<double>(findZeroCrossingMs(static_cast<float>(targetMs), 14.0f));
            isSnappedToZeroCrossing = true;
        }
        else
        {
            isSnappedToZeroCrossing = false;
        }

        targetMs = juce::jlimit(0.0, maxAllowedMs, targetMs);
        startOffsetMs = static_cast<float>(targetMs);

        // MITOSIS 準拠: Start マーカー移動に連動して FadeIn をアンカー相対調整 + ペア衝突解消 (全レーン対応)
        {
            const double newLenMs = std::max(0.0, static_cast<double>(endOffsetMs) - static_cast<double>(startOffsetMs));
            if (dragAnchorFadeInActive)
                fadeInMs = static_cast<float>(juce::jlimit(0.0, newLenMs, dragAnchorFadeInEndMs - static_cast<double>(startOffsetMs)));
            else
                fadeInMs = static_cast<float>(juce::jlimit(0.0, newLenMs, static_cast<double>(fadeInMs)));
            fadeOutMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, newLenMs - static_cast<double>(fadeInMs)), static_cast<double>(fadeOutMs)));
            updateFadeToProcessor(false);
        }

        synchronizeToTargetSliders(startOffsetMs, endOffsetMs, false);
        repaint();
        break;
    }
    case DragMode::EndMarker:
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        double deltaMs = static_cast<double>(e.position.x - dragStartMouseXf) * msPerPixel;
        double minMarginMs = (1.0 / sampleRate) * 1000.0;
        double minAllowedMs = std::min(totalMs, static_cast<double>(startOffsetMs) + minMarginMs);
        double targetMs = juce::jlimit(minAllowedMs, totalMs, dragStartParamMs + deltaMs);

        if (shouldSnap)
        {
            targetMs = static_cast<double>(findZeroCrossingMs(static_cast<float>(targetMs), 14.0f));
            isSnappedToZeroCrossing = true;
        }
        else
        {
            isSnappedToZeroCrossing = false;
        }

        targetMs = juce::jlimit(minAllowedMs, totalMs, targetMs);
        endOffsetMs = static_cast<float>(targetMs);

        // MITOSIS 準拠: End マーカー移動に連動して FadeOut をアンカー相対調整 + ペア衝突解消 (全レーン対応)
        {
            const double newLenMs = std::max(0.0, static_cast<double>(endOffsetMs) - static_cast<double>(startOffsetMs));
            if (dragAnchorFadeOutActive)
                fadeOutMs = static_cast<float>(juce::jlimit(0.0, newLenMs, static_cast<double>(endOffsetMs) - dragAnchorFadeOutStartMs));
            else
                fadeOutMs = static_cast<float>(juce::jlimit(0.0, newLenMs, static_cast<double>(fadeOutMs)));
            fadeInMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, newLenMs - static_cast<double>(fadeOutMs)), static_cast<double>(fadeInMs)));
            updateFadeToProcessor(false);
        }

        synchronizeToTargetSliders(startOffsetMs, endOffsetMs, false);
        repaint();
        break;
    }
    case DragMode::FadeInHandle:
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        double deltaMs = static_cast<double>(e.position.x - dragStartMouseXf) * msPerPixel;
        const float lenMs = std::max(0.0f, endOffsetMs - startOffsetMs);
        fadeInMs = juce::jlimit(0.0f, lenMs, static_cast<float>(dragStartParamMs + deltaMs));
        // MITOSIS resolveFadePairAfterInEdit 準拠
        fadeOutMs = juce::jlimit(0.0f, std::max(0.0f, lenMs - fadeInMs), fadeOutMs);
        updateFadeToProcessor(false);
        repaint();
        break;
    }
    case DragMode::FadeOutHandle:
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        double deltaMs = static_cast<double>(dragStartMouseXf - e.position.x) * msPerPixel;
        const float lenMs = std::max(0.0f, endOffsetMs - startOffsetMs);
        fadeOutMs = juce::jlimit(0.0f, lenMs, static_cast<float>(dragStartParamMs + deltaMs));
        // MITOSIS resolveFadePairAfterOutEdit 準拠
        fadeInMs = juce::jlimit(0.0f, std::max(0.0f, lenMs - fadeOutMs), fadeInMs);
        updateFadeToProcessor(false);
        repaint();
        break;
    }
    case DragMode::FadeInTension:
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        float dy = dragStartPos.y - static_cast<float>(e.y);
        fadeInTension = juce::jlimit(-1.0f, 1.0f, dragStartTension + dy / 40.0f);
        updateFadeToProcessor(false);
        repaint();
        break;
    }
    case DragMode::FadeOutTension:
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        float dy = dragStartPos.y - static_cast<float>(e.y);
        fadeOutTension = juce::jlimit(-1.0f, 1.0f, dragStartTension + dy / 40.0f);
        updateFadeToProcessor(false);
        repaint();
        break;
    }
    case DragMode::LoopStartMarker:
    case DragMode::LoopEndMarker:
    {
        if (processor == nullptr || dragLoopRefTotalMs <= 0.0) break;
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        const double srUse = (processor->getFileSampleRate() > 0.0) ? processor->getFileSampleRate() : 44100.0;
        const double minGapMs = (32.0 / srUse) * 1000.0;
        const double fmS = (endOffsetMs > 0.0f && startOffsetMs > 0.0f) ? static_cast<double>(startOffsetMs) : 0.0;
        const double fmE = (endOffsetMs > 0.0f) ? std::min(dragLoopRefTotalMs, static_cast<double>(endOffsetMs)) : dragLoopRefTotalMs;
        double targetMs = static_cast<double>(getMsFromX(e.position.x));

        if (currentDragMode == DragMode::LoopStartMarker)
        {
            const double curLeMs = juce::jlimit(fmS + minGapMs, fmE, dragLoopLeMs);
            targetMs = juce::jlimit(fmS, std::max(fmS, curLeMs - minGapMs), targetMs);
            const float newRatio = juce::jlimit(0.0f, 0.998f, static_cast<float>(targetMs / dragLoopRefTotalMs));
            if (auto* p = processor->apvts.getParameter("samplerLoopStart"))
                p->setValueNotifyingHost(p->convertTo0to1(newRatio));
        }
        else
        {
            const double curLsMs = juce::jlimit(fmS, std::max(fmS, fmE - minGapMs), dragLoopLsMs);
            targetMs = juce::jlimit(std::min(fmE, curLsMs + minGapMs), fmE, targetMs);
            const float newRatio = juce::jlimit(0.002f, 1.0f, static_cast<float>(targetMs / dragLoopRefTotalMs));
            if (auto* p = processor->apvts.getParameter("samplerLoopEnd"))
                p->setValueNotifyingHost(p->convertTo0to1(newRatio));
        }
        repaint();
        break;
    }
    case DragMode::LoopXfadeHandle:
    {
        if (processor == nullptr || dragLoopLeMs <= dragLoopLsMs) break;
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        const double curMs = static_cast<double>(getMsFromX(e.position.x));
        const double lpLen = std::max(1.0, dragLoopLeMs - dragLoopLsMs);
        const float xfRatio = juce::jlimit(0.0f, 0.45f, static_cast<float>((dragLoopLeMs - curMs) / lpLen));
        if (auto* p = processor->apvts.getParameter("samplerLoopXfade"))
            p->setValueNotifyingHost(p->convertTo0to1(xfRatio));
        repaint();
        break;
    }
    case DragMode::ScrollWaveform:
    {
        if (e.position.getDistanceFrom(pointerDownPos) > 4.0f)
        {
            float dx = dragStartPos.x - static_cast<float>(e.x);
            viewOffsetMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, totalMs - visibleMs),
                static_cast<double>(dragStartViewOffsetMs) + static_cast<double>(dx) * msPerPixel));
            needsWaveformCacheUpdate = true;
            repaint();
        }
        break;
    }
    case DragMode::ScrollBarThumb:
    {
        float dx = static_cast<float>(e.x) - dragStartPos.x;
        double msPerPix = totalMs / static_cast<double>(getWidth());
        viewOffsetMs = static_cast<float>(juce::jlimit(0.0, std::max(0.0, totalMs - visibleMs),
            static_cast<double>(scrollThumbDragStartOffset) + static_cast<double>(dx) * msPerPix));
        needsWaveformCacheUpdate = true;
        repaint();
        break;
    }
    default:
        break;
    }
}

void WaveformComponent::mouseUp(const juce::MouseEvent& e)
{
    bool shouldExpand = false;
    if (pointerDownOnEmptyArea && !e.mods.isRightButtonDown()
        && e.position.getDistanceFrom(pointerDownPos) <= 4.0f
        && onExpandRequested != nullptr)
    {
        shouldExpand = true;
    }

    if (currentDragMode == DragMode::StartMarker || currentDragMode == DragMode::EndMarker)
    {
        bool hasChanged = (currentDragMode == DragMode::StartMarker)
            ? (std::abs(startOffsetMs - static_cast<float>(dragStartParamMs)) > 0.001f)
            : (std::abs(endOffsetMs - static_cast<float>(dragStartParamMs)) > 0.001f);
        bool fadeChanged = (std::abs(fadeInMs - dragStartFadeInMs) > 0.001f || std::abs(fadeOutMs - dragStartFadeOutMs) > 0.001f);
        if (fadeChanged)
            updateFadeToProcessor(false);
        synchronizeToTargetSliders(startOffsetMs, endOffsetMs, hasChanged || fadeChanged);
    }
    else if (currentDragMode == DragMode::FadeInHandle || currentDragMode == DragMode::FadeOutHandle ||
             currentDragMode == DragMode::FadeInTension || currentDragMode == DragMode::FadeOutTension)
    {
        bool hasChanged = false;
        if (currentDragMode == DragMode::FadeInHandle)       hasChanged = (std::abs(fadeInMs - static_cast<float>(dragStartParamMs)) > 0.001f);
        else if (currentDragMode == DragMode::FadeOutHandle) hasChanged = (std::abs(fadeOutMs - static_cast<float>(dragStartParamMs)) > 0.001f);
        else if (currentDragMode == DragMode::FadeInTension) hasChanged = (std::abs(fadeInTension - dragStartTension) > 0.001f);
        else if (currentDragMode == DragMode::FadeOutTension)hasChanged = (std::abs(fadeOutTension - dragStartTension) > 0.001f);
        updateFadeToProcessor(hasChanged);
    }

    pointerDownOnEmptyArea = false;
    dragAnchorFadeInActive = false;
    dragAnchorFadeOutActive = false;
    currentDragMode = DragMode::None;
    isSnappedToZeroCrossing = false;
    setMouseCursor(juce::MouseCursor::NormalCursor);
    repaint();

    if (shouldExpand)
    {
        juce::Component::SafePointer<WaveformComponent> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis != nullptr && safeThis->onExpandRequested != nullptr)
                safeThis->onExpandRequested();
        });
    }
}

void WaveformComponent::mouseMove(const juce::MouseEvent& e)
{
    hoverMouseX = static_cast<float>(e.x);
    repaint();

    if (endOffsetMs <= 0.0f && sampleRate > 0.0 && internalBuffer.getNumSamples() > 0)
        endOffsetMs = static_cast<float>((static_cast<double>(internalBuffer.getNumSamples()) / sampleRate) * 1000.0);

    if (endOffsetMs <= 0.0f)
    {
        setMouseCursor(juce::MouseCursor::NormalCursor);
        return;
    }

    float mx = static_cast<float>(e.x);
    float my = static_cast<float>(e.y);
    float w = static_cast<float>(getWidth());
    float h = static_cast<float>(getHeight());
    float midY = h * 0.5f;

    float startX = getXFromMs(startOffsetMs);
    float endX = getXFromMs(endOffsetMs);
    float drawEndX = std::min(w - 2.0f, endX);

    if (isLoopOverlayActive())
    {
        double refTotalMs = 0.0, lsMs = 0.0, leMs = 0.0, xfMs = 0.0;
        if (processor->getSamplerLoopBoundsMs(refTotalMs, lsMs, leMs, xfMs))
        {
            const float lx0 = getXFromMs(static_cast<float>(lsMs));
            const float lx1 = getXFromMs(static_cast<float>(leMs));
            const float xfW = std::max(0.0f, lx1 - getXFromMs(static_cast<float>(std::max(lsMs, leMs - xfMs))));
            const float xfHandleX = juce::jlimit(0.0f, w, lx1 - xfW);
            const float lsPillX = juce::jlimit(0.0f, w - 18.0f, lx0 + 1.0f);
            const float lePillX = juce::jlimit(0.0f, w - 18.0f, lx1 - 19.0f);
            if ((std::abs(mx - xfHandleX) <= 8.0f && std::abs(my - 22.0f) <= 8.0f)
                || (my <= 16.0f && mx >= lsPillX - 2.0f && mx <= lsPillX + 20.0f) || (std::abs(mx - lx0) <= 6.0f)
                || (my <= 16.0f && mx >= lePillX - 2.0f && mx <= lePillX + 20.0f) || (std::abs(mx - lx1) <= 6.0f))
            {
                setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
                return;
            }
        }
    }

    if (my <= 18.0f && ((mx >= startX - 6.0f && mx <= startX + 16.0f) || (mx >= drawEndX - 16.0f && mx <= drawEndX + 8.0f)))
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        return;
    }

    if (fadeInMs > 0.5f)
    {
        float fInStartX = std::max(0.0f, startX);
        float fInEndX = getXFromMs(startOffsetMs + fadeInMs);
        float fMidX = (fInStartX + fInEndX) * 0.5f;
        float fMidY = h - calculateFadeGain(0.5f, fadeInTension) * (h - 4.0f);
        if (std::abs(mx - fMidX) <= 10.0f && std::abs(my - fMidY) <= 10.0f)
        {
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            return;
        }
    }
    if (fadeOutMs > 0.5f)
    {
        float fOutStartX = getXFromMs(endOffsetMs - fadeOutMs);
        float fOutEndX = std::min(w, endX);
        float fMidX = (fOutStartX + fOutEndX) * 0.5f;
        float fMidY = h - calculateFadeGain(0.5f, fadeOutTension) * (h - 4.0f);
        if (std::abs(mx - fMidX) <= 10.0f && std::abs(my - fMidY) <= 10.0f)
        {
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            return;
        }
    }

    if (std::abs(my - midY) <= 16.0f)
    {
        float fInHandleX  = (fadeInMs > 0.1f) ? getXFromMs(startOffsetMs + fadeInMs) : (startX + 6.5f);
        float fOutHandleX = (fadeOutMs > 0.1f) ? getXFromMs(endOffsetMs - fadeOutMs) : (drawEndX - 6.5f);
        if (std::abs(mx - fInHandleX) <= 12.0f || std::abs(mx - fOutHandleX) <= 12.0f)
        {
            setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
    }

    float distStart = std::abs(mx - startX);
    float distEnd   = std::abs(mx - drawEndX);
    if (distStart <= 8.0f || distEnd <= 10.0f || (mx >= static_cast<float>(getWidth() - 16) && endX >= static_cast<float>(getWidth() - 4)))
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
        return;
    }

    if (zoomLevel > 1.05f && my >= getHeight() - 8)
    {
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        return;
    }

    setMouseCursor(juce::MouseCursor::NormalCursor);
}

void WaveformComponent::mouseDoubleClick(const juce::MouseEvent&)
{
    const juce::ScopedLock sl(renderLock);
    if (internalBuffer.getNumSamples() <= 0) return;

    if (zoomLevel > 1.05f)
    {
        zoomLevel = 1.0f;
        viewOffsetMs = 0.0f;
        needsWaveformCacheUpdate = true;
    }
    else
    {
        autoFitToContent();
    }
    repaint();
}

void WaveformComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const int numSamples = internalBuffer.getNumSamples();
    if (numSamples == 0 || sampleRate <= 0.0) return;

    double totalMs = (static_cast<double>(numSamples) / sampleRate) * 1000.0;

    if (e.mods.isShiftDown())
    {
        double visibleMs = totalMs / static_cast<double>(zoomLevel);
        viewOffsetMs = static_cast<float>(juce::jlimit(0.0, totalMs - visibleMs,
            static_cast<double>(viewOffsetMs) - static_cast<double>(wheel.deltaY) * visibleMs * 0.15));
        needsWaveformCacheUpdate = true;
        repaint();
        return;
    }

    float delta = (std::abs(wheel.deltaY) > 0.0001f) ? wheel.deltaY : wheel.deltaX;
    if (std::abs(delta) < 0.0001f) return;

    float mouseMs = getMsFromX(static_cast<float>(e.x));
    float factor = (delta > 0.0f) ? 1.25f : 0.8f;
    if (std::abs(delta) > 0.05f)
        factor = std::pow(1.25f, delta * 4.0f);

    float newZoom = juce::jlimit(zoomMin, zoomMax, zoomLevel * factor);
    if (std::abs(newZoom - zoomLevel) < 0.001f) return;

    zoomLevel = newZoom;
    if (zoomLevel <= 1.01f)
    {
        viewOffsetMs = 0.0f;
    }
    else
    {
        double visibleMs = totalMs / static_cast<double>(zoomLevel);
        float mouseRatio = static_cast<float>(e.x) / static_cast<float>(getWidth());
        viewOffsetMs = static_cast<float>(juce::jlimit(0.0, totalMs - visibleMs,
            static_cast<double>(mouseMs) - static_cast<double>(mouseRatio) * visibleMs));
    }
    needsWaveformCacheUpdate = true;
    repaint();
}

void WaveformComponent::synchronizeToTargetSliders(float startMs, float endMs, bool notifyProcessor)
{
    if (processor == nullptr) return;
    processor->setOffsetsFromUI(laneIndex, startMs, endMs, notifyProcessor);
}

void WaveformComponent::updateFadeToProcessor(bool triggerOfflineRender)
{
    if (processor == nullptr) return;
    processor->setFadeFromUI(laneIndex, fadeInMs, fadeOutMs, fadeInTension, fadeOutTension, triggerOfflineRender);
    if (onFadeChanged)
        onFadeChanged(fadeInMs, fadeOutMs, fadeInTension, fadeOutTension);
}
