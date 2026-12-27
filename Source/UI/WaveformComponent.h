// ==========================================
// File: WaveformComponent.h
// 精密オシロスコープ波形ビュー
// - HiDPI 物理ピクセル解像度キャッシュ
// - ステレオ L/R 統合 3 層レンダリング (Peak 外殻 + RMS コア + 1px 輪郭)
// - 動的タイムルーラー (ms) & dB グリッド
// - 極限ズーム Catmull-Rom スプライン補間 & サンプルドット
// - 精密ドラッグ HUD & リアルタイム・プレイヘッドレーザー
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "ColorPalette.h"
#include <vector>
#include <functional>

class AnatomyAudioProcessor;

class WaveformComponent final : public juce::Component
{
public:
    WaveformComponent();
    ~WaveformComponent() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setBuffer(const juce::AudioBuffer<float>& buffer, bool forceAutoFit = false);
    void setOffsets(float startMs, float endMs, double sampleRate) noexcept;
    void setFade(float inMs, float outMs, float inTension, float outTension) noexcept;
    void setRatioData(const std::vector<float>& ratios) noexcept;
    void setLaneProperties(AnatomyAudioProcessor& processor, int laneIndex) noexcept;
    void setSnapEnabled(bool enabled) noexcept { snapEnabled = enabled; repaint(); }
    void setSelected(bool selected) noexcept { isSelected = selected; repaint(); }
    void setPlayheadMs(float ms) noexcept;
    void invalidateCache() noexcept { needsWaveformCacheUpdate = true; repaint(); }
    void setExpandedMode(bool expanded) noexcept { expandedMode = expanded; repaint(); }

    void setZoomFactor(float newZoom);
    float getZoomFactor() const noexcept { return zoomLevel; }
    void resetZoom();
    void fitContent();

    void getOffsetsAndFade(float& outStartMs, float& outEndMs,
                           float& outFadeInMs, float& outFadeOutMs) const noexcept
    {
        outStartMs = startOffsetMs;
        outEndMs = endOffsetMs;
        outFadeInMs = fadeInMs;
        outFadeOutMs = fadeOutMs;
    }

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;

    void autoFitToContent();

    std::function<void()> onFocusClicked;
    std::function<void()> onExpandRequested; // 背景通常クリックで拡大画面を開く
    std::function<void(float, float, float, float)> onFadeChanged; // inMs, outMs, inTension, outTension

private:
    float getMsFromX(float x) const noexcept;
    float getXFromMs(float ms) const noexcept;
    float findZeroCrossingMs(float targetMs, float magnetPixels = 14.0f) const noexcept;
    void synchronizeToTargetSliders(float startMs, float endMs, bool notifyProcessor = true);
    void updateFadeToProcessor(bool triggerOfflineRender = true);
    juce::Colour getLaneAccentColour() const noexcept;

    mutable juce::CriticalSection renderLock;
    juce::AudioBuffer<float> internalBuffer;
    std::vector<float> componentRatios;

    // HiDPI 物理ピクセル解像度オフスクリーンキャッシュ
    juce::Image cachedWaveformImage;
    float cachedScaleFactor = 1.0f;
    bool needsWaveformCacheUpdate = true;
    void renderWaveformCache(float scaleFactor);

    // 事前計算済みオーディオ統計 (UI毎フレーム走査ゼロ)
    float cachedPeakLinear = 0.0f;
    float cachedPeakDbfs   = -100.0f;

    AnatomyAudioProcessor* processor = nullptr;
    int laneIndex = 0; // 0: FullMix, 1: Transient, 2: Tonal, 3: Layer
    bool isSelected = false;

    float startOffsetMs = 0.0f;
    float endOffsetMs = 0.0f;
    double sampleRate = 44100.0;

    // リアルタイム・プレイヘッド (ms, < 0 で非表示)
    float playheadMs = -1.0f;

    // ホバークロスヘア位置
    float hoverMouseX = -1.0f;

    // フェードパラメータ
    float fadeInMs = 0.0f;
    float fadeOutMs = 0.0f;
    float fadeInTension = 0.0f;  // -1.0 .. +1.0
    float fadeOutTension = 0.0f; // -1.0 .. +1.0

    // スナップ設定
    bool snapEnabled = true;

    // 極限ズーム ＆ スクロール
    float zoomLevel = 1.0f;
    float viewOffsetMs = 0.0f;
    static constexpr float zoomMin = 1.0f;
    static constexpr float zoomMax = 1024.0f;

    // PicoSampler 方式 高精度ドラッグ状態
    enum class DragMode { None, StartMarker, EndMarker, FadeInHandle, FadeOutHandle, FadeInTension, FadeOutTension, LoopStartMarker, LoopEndMarker, LoopXfadeHandle, ScrollWaveform, ScrollBarThumb };
    DragMode currentDragMode = DragMode::None;
    bool isLoopOverlayActive() const noexcept;

    double dragStartParamMs = 0.0;
    float dragStartTension = 0.0f;
    float dragStartMouseXf = 0.0f;
    float dragStartViewOffsetMs = 0.0f;
    juce::Point<float> dragStartPos;
    float scrollThumbDragStartOffset = 0.0f;

    // MITOSIS 準拠: Start/End 移動時のフェード相対アンカー追従状態
    bool   dragAnchorFadeInActive  = false;
    double dragAnchorFadeInEndMs   = 0.0;
    bool   dragAnchorFadeOutActive = false;
    double dragAnchorFadeOutStartMs = 0.0;
    float  dragStartFadeInMs       = 0.0f;
    float  dragStartFadeOutMs      = 0.0f;
    double dragLoopRefTotalMs      = 0.0;
    double dragLoopLsMs            = 0.0;
    double dragLoopLeMs            = 0.0;
    double dragLoopXfMs            = 0.0;

    // クリック拡大判定用 (ドラッグと分離)
    juce::Point<float> pointerDownPos;
    bool pointerDownOnEmptyArea = false;
    bool expandedMode = false;

    bool isSnappedToZeroCrossing = false;
    bool hasInitializedZoom = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WaveformComponent)
};
