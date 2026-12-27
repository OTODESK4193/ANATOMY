// ==========================================
// File: PluginEditor.h
// ANATOMY Precision Acoustic Lab Editor
// - OLED テレメトリバー & 極小ステレオ L/R LED ピークメーター
// - アスペクト追従リサイズ & ワンクリックスケール切替 (100% / 120% / 135%)
// - 4 レーンリアルタイムプレイヘッド転送
// ==========================================
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "DSP/PresetManager.h"
#include "UI/ColorPalette.h"
#include "UI/ArcDial.h"
#include "UI/ValueKnob.h"
#include "UI/GlowToggle.h"
#include "UI/DragExportButton.h"
#include "UI/FolderMenuHelper.h"
#include "UI/FullMixLaneView.h"
#include "UI/TransientLaneView.h"
#include "UI/TonalLaneView.h"
#include "UI/LayerLaneView.h"
#include "UI/SeparationBar.h"
#include "UI/SampleBrowserOverlay.h"
#include "UI/PresetBrowserOverlay.h"
#include "UI/ExpandedWaveformOverlay.h"
#include "UI/FxRackView.h"
#include <memory>

class AnatomyAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                          public juce::FileDragAndDropTarget,
                                          public juce::DragAndDropContainer,
                                          private juce::Timer
{
public:
    explicit AnatomyAudioProcessorEditor(AnatomyAudioProcessor&);
    ~AnatomyAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void updateSoloButtonStates();
    void applyHeaderButtonTheme();
    void cycleWindowScale();
    void resetAllParameters();
    void initializeAllLanes();
    void confirmThen(const juce::String& title, const juce::String& message, std::function<void()> action);
    void loadAudioFile(const juce::File& file);
    void navigateFullMixSample(bool isNext);
    void openExpandedWaveform(int laneIndex);
    void openPresetMenu();
    void openSavePresetDialog();
    void loadPresetFileWithRefresh(const juce::File& file);
    void navigatePreset(bool isNext);
    void updatePresetBarState();
    void showABContextMenu(int clickedSlot);
    juce::String getLaneDisplaySampleName(int laneIndex) const;
    void drawStereoLedMeter(juce::Graphics& g, juce::Rectangle<float> bounds) const;

    AnatomyAudioProcessor& audioProcessor;
    juce::AudioFormatManager formatManager;
    ArcDialLookAndFeel arcLookAndFeel;

    // --- 1段目: ヘッダー (Preset & A/B バー + 右アクション) ---
    ArrowNavButton prevPresetBtn { false, [] { return AnatomyColors::text; } };
    juce::TextButton presetBtn   { "INIT PRESET" };
    ArrowNavButton nextPresetBtn { true,  [] { return AnatomyColors::text; } };
    juce::TextButton savePresetBtn { "SAVE" };
    juce::TextButton abBtnA      { "A" };
    juce::TextButton abBtnB      { "B" };
    std::unique_ptr<juce::MouseListener> abMouseListenerA;
    std::unique_ptr<juce::MouseListener> abMouseListenerB;

    juce::TextButton initButton  { "INIT" };
    juce::TextButton loadButton  { "LOAD" };
    ArrowNavButton prevLoadBtn   { false, [] { return AnatomyColors::text; } };
    ArrowNavButton nextLoadBtn   { true,  [] { return AnatomyColors::text; } };
    juce::TextButton resetButton { "RST" };
    juce::TextButton scaleButton { "100%" };
    juce::ComboBox themeCombo;
    std::unique_ptr<juce::FileChooser> fileChooser;

    int scalePresetIndex = 0; // 0: 100% (1080x800), 1: 120% (1296x960), 2: 135% (1458x1080)
    juce::String hudFile, hudLength, hudSr, hudStatus;
    int lastThemeIndex = 0;
    bool wasProcessing = false;
    uint64_t lastSeenSeparationGen = 0;
    uint64_t lastFxLayoutRevision = 0;

    // リアルタイム L/R LED メーター平滑状態 (UI スレッド専用)
    float meterDispL = 0.0f;
    float meterDispR = 0.0f;
    float meterHoldL = 0.0f;
    float meterHoldR = 0.0f;
    int   meterHoldFramesL = 0;
    int   meterHoldFramesR = 0;
    int   clipLatchFrames  = 0;

    // ヘッダー内メータ領域キャッシュ
    juce::Rectangle<int> headerOledRect;
    juce::Rectangle<int> headerMeterRect;
    juce::Rectangle<int> headerPresetFrameRect;

    // --- 1.5段目: Separation Engine Bar ---
    SeparationBar separationBar;

    // --- 2段目: FullMix & Layer (50% スプリット) ---
    FullMixLaneView fullMixLane;
    LayerLaneView layerLane;

    // --- 3段目: TransientView & TonalView (50% スプリット) ---
    TransientLaneView transientLane;
    TonalLaneView tonalLane;

    // --- 4段目: Card FX Rack ---
    FxRackView fxRackView;

    // --- 独自スマートサンプルブラウザ (最前面オーバーレイ) ---
    SampleBrowserOverlay sampleBrowser;

    // --- 独自プリセットブラウザ (最前面オーバーレイ) ---
    PresetBrowserOverlay presetBrowser;

    // --- 拡大波形エディタ (最前面オーバーレイ) ---
    ExpandedWaveformOverlay expandedWaveform;
    juce::AudioBuffer<float> cachedLaneBuffers[4];
    std::vector<float> cachedFullMixRatios;

    std::unique_ptr<juce::TooltipWindow> tooltipWindow;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AnatomyAudioProcessorEditor)
};
