// ==========================================
// File: SeparationBar.h
// ANATOMY Precision Acoustic Lab: Separation Engine Bar
// - 精密セグメントモードスイッチ [TIME | HYBRID 4D]
// - 4D 解析プロファイル 3 連水平ゲージ (1-SHOT / POLY / SWP)
// - バイポーラ対応エンコーダーノブ & ダブルクリック復帰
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

        auto setupKnob = [this](ValueKnob& k, juce::Label& titleLbl, juce::Label& subLbl,
                                const juce::String& title, const juce::String& sub,
                                const juce::String& suffix, juce::Colour accent,
                                const juce::String& paramId)
        {
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxRight, false, 52, 18);
            k.setColour(juce::Slider::rotarySliderFillColourId, accent);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            k.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.setTextValueSuffix(suffix);
            k.setPopupDisplayEnabled(true, true, this);
            k.bindDefaultFromParameter(processor.apvts.getParameter(paramId));
            addAndMakeVisible(k);

            titleLbl.setText(title, juce::dontSendNotification);
            titleLbl.setFont(AnatomyColors::monoFont(9.5f, true));
            titleLbl.setJustificationType(juce::Justification::centredLeft);
            titleLbl.setColour(juce::Label::textColourId, accent);
            addAndMakeVisible(titleLbl);

            subLbl.setText(sub, juce::dontSendNotification);
            subLbl.setFont(AnatomyColors::uiFont(8.8f, false));
            subLbl.setJustificationType(juce::Justification::centredLeft);
            subLbl.setColour(juce::Label::textColourId, AnatomyColors::textDim);
            addAndMakeVisible(subLbl);
        };

        setupKnob(knobClickHold, lblClickHold, subClickHold,
                  "CLICK HOLD", "Attack window", " ms", AnatomyColors::accentTransient, "clickLength");
        setupKnob(knobSustainFade, lblSustainFade, subSustainFade,
                  "SUSTAIN FADE", "cos2 crossfade", " ms", AnatomyColors::accentTonal, "clickCurve");

        setupKnob(knobSplit, lblSplit, subSplit,
                  "SPLIT", "Tonal <-> Trans", " %", AnatomyColors::accentTransient, "hybridSplit");
        setupKnob(knobFocus, lblFocus, subFocus,
                  "FOCUS", "Mask sharpness", " %", AnatomyColors::accentFull, "hybridFocus");
        setupKnob(knobNoise, lblNoise, subNoise,
                  "NOISE", "Tonal / Auto / Tr", " %", AnatomyColors::accentTonal, "hybridNoise");
        setupKnob(knobTight, lblTight, subTight,
                  "TIGHT", "De-ring / Gate", " %", AnatomyColors::peach, "hybridTight");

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
            b.setToggleState(active, juce::dontSendNotification);
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::scopeBg);
            b.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(0.28f));
            b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
            b.setColour(juce::TextButton::textColourOnId, accent.brighter(0.20f));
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
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool isHybrid = (lastModeIndex == static_cast<int>(SeparationMode::Hybrid4D));
        const juce::Colour modeAccent = isHybrid ? AnatomyColors::accentFull : AnatomyColors::accentTransient;

        // シャーシパネル背景
        AnatomyDraw::drawChassisPanel(g, bounds, modeAccent, false, 6.0f);

        // 左端アクセントバー
        g.setColour(modeAccent.withAlpha(0.85f));
        g.fillRoundedRectangle(1.0f, 8.0f, 2.5f, bounds.getHeight() - 16.0f, 1.0f);

        // 左セクションタイトル + 稼働 LED
        g.setColour(modeAccent);
        g.fillEllipse(12.0f, 8.5f, 5.0f, 5.0f);
        g.setFont(AnatomyColors::monoFont(9.0f, true));
        g.setColour(modeAccent.brighter(0.12f));
        g.drawText("SPLICE ENGINE", 21, 5, 130, 13, juce::Justification::centredLeft);

        g.setFont(AnatomyColors::monoFont(8.0f, false));
        g.setColour(AnatomyColors::textDim.withAlpha(0.75f));
        g.drawText(isHybrid ? "4D SPECTRAL" : "TIME DOMAIN", 160, 5, 102, 13, juce::Justification::centredRight);

        // セグメントスイッチ背後のリセスド溝
        const juce::Rectangle<float> segWell(10.0f, 20.5f, 254.0f, 26.0f);
        AnatomyDraw::drawRecessedWell(g, segWell, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(segWell, 4.5f, 0.8f);

        // 下段: 4D プロファイル 3 連ミニ水平ゲージ / Time モードガイド
        if (!isHybrid)
        {
            g.setFont(AnatomyColors::monoFont(8.5f, false));
            g.setColour(AnatomyColors::textDim.withAlpha(0.85f));
            g.drawText("COS2 CROSSFADE  //  PERFECT RECONSTRUCTION", 12, 51, 254, 13, juce::Justification::centredLeft, true);
        }
        else if (lastProfile.valid)
        {
            auto drawMiniGauge = [&](int gx, int gw, const juce::String& tag, float val, juce::Colour col)
            {
                const float clamped = juce::jlimit(0.0f, 1.0f, val);
                g.setFont(AnatomyColors::monoFont(7.8f, true));
                g.setColour(AnatomyColors::textDim);
                g.drawText(tag, gx, 50, 30, 14, juce::Justification::centredLeft, false);

                const float barX = static_cast<float>(gx + 31);
                const float barW = static_cast<float>(gw - 58);
                const float barY = 54.5f;
                g.setColour(AnatomyColors::scopeBg);
                g.fillRoundedRectangle(barX, barY, barW, 5.0f, 2.0f);
                if (clamped > 0.01f)
                {
                    g.setColour(col.withAlpha(0.90f));
                    g.fillRoundedRectangle(barX, barY, barW * clamped, 5.0f, 2.0f);
                }

                g.setColour(col.brighter(0.15f));
                g.drawText(juce::String(juce::roundToInt(clamped * 100.0f)) + "%",
                           static_cast<int>(barX + barW) + 2, 50, 26, 14, juce::Justification::centredRight, false);
            };

            drawMiniGauge(12,  82, "1SH", lastProfile.oneShotScore,    AnatomyColors::accentTransient);
            drawMiniGauge(98,  82, "PLY", lastProfile.polyphonicScore, AnatomyColors::accentFull);
            drawMiniGauge(184, 82, "SWP", lastProfile.pitchSweepScore, AnatomyColors::peach);
        }
        else
        {
            g.setFont(AnatomyColors::monoFont(8.5f, false));
            g.setColour(AnatomyColors::textDim.withAlpha(0.80f));
            g.drawText("AUTO PROFILE: LOAD SAMPLE TO ANALYZE", 12, 51, 254, 13, juce::Justification::centredLeft, true);
        }

        // 縦仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(274, 8, 1, getHeight() - 16);

        // Time モード時の右側計器補足ガイド
        if (!isHybrid)
        {
            const int hintX = 286 + 388;
            if (getWidth() - hintX > 140)
            {
                const juce::Rectangle<float> hintBox(static_cast<float>(hintX), 14.0f,
                                                     static_cast<float>(getWidth() - hintX - 14),
                                                     static_cast<float>(getHeight() - 28));
                AnatomyDraw::drawRecessedWell(g, hintBox, 4.0f);
                g.setColour(AnatomyColors::panelLine);
                g.drawRoundedRectangle(hintBox, 4.0f, 0.75f);

                g.setColour(AnatomyColors::accentTransient.withAlpha(0.75f));
                g.setFont(AnatomyColors::monoFont(8.8f, true));
                g.drawText("NULL-TEST PERFECT RECONSTRUCTION",
                           hintBox.toNearestInt().reduced(10, 4).removeFromTop(16),
                           juce::Justification::centredLeft, true);

                g.setColour(AnatomyColors::textDim.withAlpha(0.82f));
                g.setFont(AnatomyColors::monoFont(8.4f, false));
                g.drawText("Trans(t) + Tonal(t) == Original(t)  |  Sample-start split",
                           hintBox.toNearestInt().reduced(10, 4).removeFromBottom(16),
                           juce::Justification::centredLeft, true);
            }
        }
    }

    void resized() override
    {
        btnModeTime.setBounds(12, 22, 102, 23);
        btnModeHybrid.setBounds(116, 22, 146, 23);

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

        const int timeSlotW = 186;
        placeModule(knobClickHold,   lblClickHold,   subClickHold,   areaX,                 timeSlotW, getHeight());
        placeModule(knobSustainFade, lblSustainFade, subSustainFade, areaX + timeSlotW + 8, timeSlotW, getHeight());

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

    ValueKnob knobClickHold, knobSustainFade;
    juce::Label lblClickHold, subClickHold;
    juce::Label lblSustainFade, subSustainFade;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachClickHold;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachSustainFade;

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
