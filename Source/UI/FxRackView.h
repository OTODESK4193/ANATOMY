// ==========================================
// File: FxRackView.h
// ANATOMY 4段目 FXラックパネル (Granular同等カード形式)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "FxSlotCard.h"
#include "AllPassUiHelpers.h"
#include "FxVisualizers.h"
#include "ValueKnob.h"
#include "ColorPalette.h"
#include <array>
#include <vector>
#include <memory>

class FxRackView final : public juce::Component,
                         public juce::DragAndDropContainer
{
public:
    explicit FxRackView(AnatomyAudioProcessor& processor);
    ~FxRackView() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void setTargetRoute(TargetRoute route);
    TargetRoute getTargetRoute() const { return activeRoute; }

    void updateAllCardStates();
    void synchronizeDetailsFromParameters();
    void resetAllSlotsToDefault();
    void syncFromProcessorLayout();
    void updateThemeColors();

    std::function<void(TargetRoute)> onRouteTabChanged;

private:
    void selectSlot(int slot);
    void swapSlots(int a, int b);
    void handleSlotTypeChanged(int slot);
    void rebuildDetails();
    void layoutDetails();

    juce::String getPrefix() const;
    int getSlotEffectType(int slot) const;

    AnatomyAudioProcessor& proc;
    TargetRoute activeRoute = TargetRoute::Transient;

    // レーンごとの6スロットのFX種別保持 (-1 = None, 0..5 = 各種FX)
    static constexpr int kNumSlots = 6;
    std::array<std::array<int, kNumSlots>, 4> laneSlotTypes;

    // タブボタン
    juce::TextButton btnTabTransient{ "TRANSIENT FX" };
    juce::TextButton btnTabTonal{ "TONAL FX" };
    juce::TextButton btnTabFullMix{ "FULL MIX FX" };
    juce::TextButton btnTabLayer{ "LAYER FX" };

    // 6スロットカード
    std::array<std::unique_ptr<FxSlotCard>, kNumSlots> cards;
    int selectedSlot = 0;

    // 詳細パラメータコントロール群
    std::vector<std::unique_ptr<ValueKnob>> detailKnobs;
    std::vector<std::unique_ptr<juce::Label>> detailKnobLabels;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> detailAttachments;

    // 特殊コントロール (SatType用コンボ、LimMode用コンボ、Noise用ラジオボタン、OTT用BANDSボタン等)
    juce::ComboBox satTypeCombo;
    juce::Label satTypeLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> satTypeAttachment;

    juce::ComboBox limModeCombo;
    juce::Label limModeLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> limModeAttachment;

    std::vector<std::unique_ptr<juce::TextButton>> noiseTypeButtons;
    juce::TextButton ottBandsBtn{ "BANDS" };
    juce::TextButton ottBandSelectBtns[3];
    bool showOttBands = false;
    int selectedOttBand = 0; // 0=Low, 1=Mid, 2=High

    // OTTx2 専用コントロール
    juce::TextButton ottStageBtns[2]; // 0=STAGE 1, 1=STAGE 2
    int selectedOttStage = 0;         // 0=Stage 1, 1=Stage 2
    juce::ComboBox ottPhaseModeCombo;
    juce::Label ottPhaseModeLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> ottPhaseModeAttachment;
    juce::TextButton ottXoverLinkBtn{ "XO LINK" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> ottXoverLinkAttachment;

    // AP_Filter 専用コントロール (×2/×4 排他トグル, Safety Clip, 群遅延カーブ)
    juce::TextButton apX2Btn{ "x2" };
    juce::TextButton apX4Btn{ "x4" };
    std::unique_ptr<MultiplierButtonAttachment> apModeAttachment;
    juce::TextButton apClipBtn{ "SAFETY CLIP" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> apClipAttachment;
    GroupDelayView apGroupDelayView;
    FxMeterDisplay fxMeterDisplay;

    // UI スレッド専用リアルタイムメーター平滑状態 (OTT 3バンド / Glue / Limiter)
    std::array<float, 3> dispOttEnvDb  { { -60.0f, -60.0f, -60.0f } };
    std::array<float, 3> dispOttGainDb { { 0.0f, 0.0f, 0.0f } };
    float dispGlueEnvDb = -60.0f;
    float dispGlueGrDb  = 0.0f;
    float dispLimInDb   = -60.0f;
    float dispLimGrDb   = 0.0f;
    int   lastMeterRouteIdx = -1;
    int   lastMeterFxType   = -1;
    int   lastMeterOttStage = -1;

    void resetLiveMeters() noexcept
    {
        dispOttEnvDb  = { -60.0f, -60.0f, -60.0f };
        dispOttGainDb = { 0.0f, 0.0f, 0.0f };
        dispGlueEnvDb = -60.0f;
        dispGlueGrDb  = 0.0f;
        dispLimInDb   = -60.0f;
        dispLimGrDb   = 0.0f;
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxRackView)
};
