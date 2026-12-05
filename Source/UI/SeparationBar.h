// ==========================================
// File: SeparationBar.h
// ANATOMY V1.3.0: 独立 Separation Engine Bar
// [TIME | HYBRID 4D] モード切替 + モード連動ノブ + 自動プロファイル表示
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "ValueKnob.h"
#include "ColorPalette.h"
#include <memory>

class SeparationBar final : public juce::Component
{
public:
    explicit SeparationBar(AnatomyAudioProcessor& p) : processor(p)
    {
        // --- モード切替ボタン (TIME / HYBRID 4D) ---
        auto setupModeBtn = [this](juce::TextButton& b, const juce::String& text, int modeIdx)
        {
            b.setButtonText(text);
            b.setClickingTogglesState(false);
            b.onClick = [this, modeIdx]
            {
                if (auto* param = processor.apvts.getParameter("sepMode"))
                    param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(modeIdx)));
                syncFromProcessor(true);
            };
            addAndMakeVisible(b);
        };

        setupModeBtn(btnModeTime,   "TIME",      0);
        setupModeBtn(btnModeHybrid, "HYBRID 4D", 1);

        // --- ノブ生成ヘルパー (横型コンパクトモジュール) ---
        auto setupKnob = [this](ValueKnob& k, juce::Label& titleLbl, juce::Label& subLbl,
                                const juce::String& title, const juce::String& sub,
                                const juce::String& suffix, juce::Colour accent)
        {
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 18);
            k.setColour(juce::Slider::rotarySliderFillColourId, accent);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            k.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.setTextValueSuffix(suffix);
            k.setPopupDisplayEnabled(true, true, this);
            addAndMakeVisible(k);

            titleLbl.setText(title, juce::dontSendNotification);
            titleLbl.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
            titleLbl.setJustificationType(juce::Justification::centredLeft);
            titleLbl.setColour(juce::Label::textColourId, accent);
            addAndMakeVisible(titleLbl);

            subLbl.setText(sub, juce::dontSendNotification);
            subLbl.setFont(juce::Font(juce::FontOptions(9.0f)));
            subLbl.setJustificationType(juce::Justification::centredLeft);
            subLbl.setColour(juce::Label::textColourId, AnatomyColors::textDim);
            addAndMakeVisible(subLbl);
        };

        // Time-Domain モード用ノブ (2基)
        setupKnob(knobClickHold, lblClickHold, subClickHold,
                  "CLICK HOLD", "Attack window", " ms", AnatomyColors::accentTransient);
        setupKnob(knobSustainFade, lblSustainFade, subSustainFade,
                  "SUSTAIN FADE", "cos2 crossfade", " ms", AnatomyColors::accentTonal);

        // Hybrid 4D モード用ノブ (4基)
        setupKnob(knobSplit, lblSplit, subSplit,
                  "SPLIT", "Tonal <-> Trans", " %", AnatomyColors::accentTransient);
        setupKnob(knobFocus, lblFocus, subFocus,
                  "FOCUS", "Mask sharpness", " %", AnatomyColors::accentFull);
        setupKnob(knobNoise, lblNoise, subNoise,
                  "NOISE", "Tonal / Auto / Tr", " %", AnatomyColors::accentTonal);
        setupKnob(knobTight, lblTight, subTight,
                  "TIGHT", "De-ring / Gate", " %", AnatomyColors::peach);

        attachClickHold   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "clickLength", knobClickHold);
        attachSustainFade = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "clickCurve",  knobSustainFade);

        attachSplit = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridSplit", knobSplit);
        attachFocus = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridFocus", knobFocus);
        attachNoise = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridNoise", knobNoise);
        attachTight = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridTight", knobTight);

        syncFromProcessor(true);
    }

    ~SeparationBar() override = default;

    void syncFromProcessor(bool force = false)
    {
        const int modeIdx = static_cast<int>(processor.getSeparationMode());
        const auto profile = processor.getSeparationProfile();

        const bool modeChanged = (modeIdx != lastModeIndex);
        const bool profileChanged = (profile.valid != lastProfile.valid)
            || (std::abs(profile.oneShotScore - lastProfile.oneShotScore) > 0.01f)
            || (std::abs(profile.polyphonicScore - lastProfile.polyphonicScore) > 0.01f)
            || (std::abs(profile.pitchSweepScore - lastProfile.pitchSweepScore) > 0.01f);

        if (!force && !modeChanged && !profileChanged)
            return;

        lastModeIndex = modeIdx;
        lastProfile = profile;
        const bool isHybrid = (modeIdx == static_cast<int>(SeparationMode::Hybrid4D));

        updateThemeColors();

        // ノブ表示切替
        knobClickHold.setVisible(!isHybrid);
        lblClickHold.setVisible(!isHybrid);
        subClickHold.setVisible(!isHybrid);
        knobSustainFade.setVisible(!isHybrid);
        lblSustainFade.setVisible(!isHybrid);
        subSustainFade.setVisible(!isHybrid);

        knobSplit.setVisible(isHybrid);
        lblSplit.setVisible(isHybrid);
        subSplit.setVisible(isHybrid);
        knobFocus.setVisible(isHybrid);
        lblFocus.setVisible(isHybrid);
        subFocus.setVisible(isHybrid);
        knobNoise.setVisible(isHybrid);
        lblNoise.setVisible(isHybrid);
        subNoise.setVisible(isHybrid);
        knobTight.setVisible(isHybrid);
        lblTight.setVisible(isHybrid);
        subTight.setVisible(isHybrid);

        repaint();
    }

    void updateThemeColors()
    {
        const bool isHybrid = (lastModeIndex == static_cast<int>(SeparationMode::Hybrid4D));

        auto applyModeBtnStyle = [](juce::TextButton& b, bool active, juce::Colour accent)
        {
            b.setColour(juce::TextButton::buttonColourId, active ? accent.withAlpha(0.24f) : AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, active ? accent : AnatomyColors::textDim);
        };

        applyModeBtnStyle(btnModeTime,   !isHybrid, AnatomyColors::accentTransient);
        applyModeBtnStyle(btnModeHybrid,  isHybrid, AnatomyColors::accentFull);

        auto applyKnobColor = [](ValueKnob& k, juce::Label& l, juce::Label& s, juce::Colour accent)
        {
            k.setColour(juce::Slider::rotarySliderFillColourId, accent);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            l.setColour(juce::Label::textColourId, accent);
            s.setColour(juce::Label::textColourId, AnatomyColors::textDim);
        };

        applyKnobColor(knobClickHold,   lblClickHold,   subClickHold,   AnatomyColors::accentTransient);
        applyKnobColor(knobSustainFade, lblSustainFade, subSustainFade, AnatomyColors::accentTonal);
        applyKnobColor(knobSplit,       lblSplit,       subSplit,       AnatomyColors::accentTransient);
        applyKnobColor(knobFocus,       lblFocus,       subFocus,       AnatomyColors::accentFull);
        applyKnobColor(knobNoise,       lblNoise,       subNoise,       AnatomyColors::accentTonal);
        applyKnobColor(knobTight,       lblTight,       subTight,       AnatomyColors::peach);
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool isHybrid = (lastModeIndex == static_cast<int>(SeparationMode::Hybrid4D));

        // パネル背景
        g.setColour(AnatomyColors::panel);
        g.fillRoundedRectangle(bounds, 8.0f);

        // 外枠
        g.setColour(isHybrid ? AnatomyColors::accentFull.withAlpha(0.45f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, 1.0f);

        // 左セクションタイトル
        g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
        g.setColour(isHybrid ? AnatomyColors::accentFull : AnatomyColors::accentTransient);
        g.drawText("SEPARATION ENGINE", 12, 5, 220, 14, juce::Justification::centredLeft);

        // 下段プロファイル / エンジンステータスバッジ
        g.setFont(juce::Font(juce::FontOptions(9.5f)));
        if (!isHybrid)
        {
            g.setColour(AnatomyColors::textDim);
            g.drawText("Classic Time-Domain cos2 Crossfade", 12, 51, 250, 14, juce::Justification::centredLeft);
        }
        else if (lastProfile.valid)
        {
            const int onePct  = juce::roundToInt(lastProfile.oneShotScore * 100.0f);
            const int polyPct = juce::roundToInt(lastProfile.polyphonicScore * 100.0f);
            const int swpPct  = juce::roundToInt(lastProfile.pitchSweepScore * 100.0f);
            const juce::String badge = "AUTO  1-SHOT " + juce::String(onePct) + "%  |  POLY "
                                     + juce::String(polyPct) + "%  |  SWP " + juce::String(swpPct) + "%";
            g.setColour(AnatomyColors::accentFull.withAlpha(0.90f));
            g.drawText(badge, 12, 51, 255, 14, juce::Justification::centredLeft, true);
        }
        else
        {
            g.setColour(AnatomyColors::textDim);
            g.drawText("4D Multi-Scale (Time/Freq/Dyn/Phase)", 12, 51, 250, 14, juce::Justification::centredLeft);
        }

        // 縦仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(274, 8, 1, getHeight() - 16);

        // Time モード時の右側補足ガイド
        if (!isHybrid)
        {
            const int hintX = 286 + 380;
            if (getWidth() - hintX > 140)
            {
                g.setColour(AnatomyColors::textDim.withAlpha(0.75f));
                g.setFont(juce::Font(juce::FontOptions(10.0f)));
                g.drawText("Sample-start time split  |  Perfect Reconstruction (Trans + Tonal = Original)",
                           hintX, 0, getWidth() - hintX - 14, getHeight(),
                           juce::Justification::centredLeft, true);
            }
        }
    }

    void resized() override
    {
        // 左ブロック: モード切替セグメントボタン
        btnModeTime.setBounds(12, 23, 98, 23);
        btnModeHybrid.setBounds(114, 23, 146, 23);

        // 右ブロック: ノブモジュール配置
        const int areaX = 286;
        const int areaW = getWidth() - areaX - 10;

        auto placeModule = [](ValueKnob& k, juce::Label& titleLbl, juce::Label& subLbl, int x, int w, int h)
        {
            const int knobAreaW = 54;
            const int textBoxW  = 54;
            const int sliderW   = knobAreaW + textBoxW;
            const int sliderH   = 48;
            const int sliderY   = (h - sliderH) / 2;

            k.setBounds(x, sliderY, sliderW, sliderH);
            titleLbl.setBounds(x + knobAreaW + 2, 7, std::max(44, w - knobAreaW - 6), 14);
            subLbl.setBounds(x + knobAreaW + 2, h - 19, std::max(44, w - knobAreaW - 6), 13);
        };

        // Time モード (2基)
        const int timeSlotW = 185;
        placeModule(knobClickHold,   lblClickHold,   subClickHold,   areaX,                 timeSlotW, getHeight());
        placeModule(knobSustainFade, lblSustainFade, subSustainFade, areaX + timeSlotW + 8, timeSlotW, getHeight());

        // Hybrid 4D モード (4基均等)
        const int hybridSlotW = std::max(140, areaW / 4);
        placeModule(knobSplit, lblSplit, subSplit, areaX + hybridSlotW * 0, hybridSlotW, getHeight());
        placeModule(knobFocus, lblFocus, subFocus, areaX + hybridSlotW * 1, hybridSlotW, getHeight());
        placeModule(knobNoise, lblNoise, subNoise, areaX + hybridSlotW * 2, hybridSlotW, getHeight());
        placeModule(knobTight, lblTight, subTight, areaX + hybridSlotW * 3, hybridSlotW, getHeight());
    }

private:
    AnatomyAudioProcessor& processor;

    juce::TextButton btnModeTime;
    juce::TextButton btnModeHybrid;

    // Time-Domain 用
    ValueKnob knobClickHold, knobSustainFade;
    juce::Label lblClickHold, subClickHold;
    juce::Label lblSustainFade, subSustainFade;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachClickHold;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachSustainFade;

    // Hybrid 4D 用
    ValueKnob knobSplit, knobFocus, knobNoise, knobTight;
    juce::Label lblSplit, subSplit;
    juce::Label lblFocus, subFocus;
    juce::Label lblNoise, subNoise;
    juce::Label lblTight, subTight;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachSplit;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachFocus;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachNoise;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachTight;

    int lastModeIndex = -1;
    SeparationProfile lastProfile;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SeparationBar)
};
