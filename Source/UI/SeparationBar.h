// ==========================================
// File: SeparationBar.h
// ANATOMY Precision Acoustic Lab: Separation & Sampler Engine Bar
// - 3 モード切替スイッチ [ TIME | HYBRID | SAMPLER ]
// - Time:    cos^2 クロスフェード (Click Hold / Sustain Fade)
// - Hybrid:  4D スペクトル解析プロファイル 3 連水平ゲージ + 4 軸ノブ
// - Sampler: Repitch / Stretch 切替 + Root Note + 高精度カーブ ADSR (ライブカーブ描画付)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "../DSP/SamplerAdsr.h"
#include "ValueKnob.h"
#include "GlowToggle.h"
#include "ColorPalette.h"
#include <memory>
#include <cmath>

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

        setupModeBtn(btnModeTime,    "TIME",    0);
        setupModeBtn(btnModeHybrid,  "HYBRID",  1);
        setupModeBtn(btnModeSampler, "SAMPLER", 2);

        // Sampler Repitch / Stretch 切替ボタン (左エリア下段)
        auto setupSamplerPitchBtn = [this](juce::TextButton& b, const juce::String& text, int modeVal)
        {
            b.setButtonText(text);
            b.setClickingTogglesState(false);
            b.onClick = [this, modeVal]
            {
                if (auto* param = processor.apvts.getParameter("samplerMode"))
                    param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(modeVal)));
                syncFromProcessor(true);
            };
            addChildComponent(b);
        };
        setupSamplerPitchBtn(btnSamplerRepitch, "REPITCH", 0);
        setupSamplerPitchBtn(btnSamplerStretch, "STRETCH", 1);

        // Sampler Mono / Poly (12音) 切替ボタン
        auto setupSamplerPolyBtn = [this](juce::TextButton& b, const juce::String& text, int polyVal)
        {
            b.setButtonText(text);
            b.setClickingTogglesState(false);
            b.onClick = [this, polyVal]
            {
                if (auto* param = processor.apvts.getParameter("samplerPolyMode"))
                    param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(polyVal)));
                syncFromProcessor(true);
            };
            addChildComponent(b);
        };
        setupSamplerPolyBtn(btnSamplerMono, "MONO",    0);
        setupSamplerPolyBtn(btnSamplerPoly, "POLY 12", 1);

        // Time / Hybrid 横配置モジュールノブ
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
            titleLbl.setFont(AnatomyColors::monoFont(9.2f, true));
            titleLbl.setJustificationType(juce::Justification::centredLeft);
            titleLbl.setColour(juce::Label::textColourId, accent);
            addAndMakeVisible(titleLbl);

            subLbl.setText(sub, juce::dontSendNotification);
            subLbl.setFont(AnatomyColors::uiFont(8.6f, false));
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

        // Sampler コンパクト縦配置ノブ (ROOT + ADSR + CRV)
        auto setupSamplerKnob = [this](ValueKnob& k, juce::Label& lbl,
                                       const juce::String& title, const juce::String& suffix,
                                       juce::Colour accent, const juce::String& paramId)
        {
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 62, 12);
            k.setColour(juce::Slider::rotarySliderFillColourId, accent);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            k.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.setTextValueSuffix(suffix);
            k.setPopupDisplayEnabled(true, true, this);
            k.bindDefaultFromParameter(processor.apvts.getParameter(paramId));
            addChildComponent(k);

            lbl.setText(title, juce::dontSendNotification);
            lbl.setFont(AnatomyColors::monoFont(8.4f, true));
            lbl.setJustificationType(juce::Justification::centred);
            lbl.setColour(juce::Label::textColourId, accent);
            addChildComponent(lbl);
        };

        setupSamplerKnob(knobRoot,  lblRoot,  "ROOT", "",    AnatomyColors::sage,            "samplerRootNote");
        setupSamplerKnob(knobAtk,   lblAtk,   "ATK",  " ms", AnatomyColors::accentTransient, "samplerAtk");
        setupSamplerKnob(knobDec,   lblDec,   "DEC",  " ms", AnatomyColors::accentFull,      "samplerDec");
        setupSamplerKnob(knobSus,   lblSus,   "SUS",  "",    AnatomyColors::peach,           "samplerSus");
        setupSamplerKnob(knobRel,   lblRel,   "REL",  " ms", AnatomyColors::accentTonal,     "samplerRel");
        setupSamplerKnob(knobCurve, lblCurve, "CRV",  "",    AnatomyColors::rose,            "samplerCurve");

        attachClickHold   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "clickLength", knobClickHold);
        attachSustainFade = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "clickCurve",  knobSustainFade);

        attachSplit = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridSplit", knobSplit);
        attachFocus = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridFocus", knobFocus);
        attachNoise = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridNoise", knobNoise);
        attachTight = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "hybridTight", knobTight);

        attachRoot  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerRootNote", knobRoot);
        attachAtk   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerAtk",      knobAtk);
        attachDec   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerDec",      knobDec);
        attachSus   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerSus",      knobSus);
        attachRel   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerRel",      knobRel);
        attachCurve = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerCurve",    knobCurve);

        // SliderAttachment が textFromValueFunction を上書きするため、必ずアタッチ後に設定する
        knobRoot.textFromValueFunction = [](double v) -> juce::String {
            const int note = juce::jlimit(0, 127, juce::roundToInt(v));
            return juce::MidiMessage::getMidiNoteName(note, true, true, 4);
        };
        knobRoot.valueFromTextFunction = [](const juce::String& t) -> double {
            return t.getDoubleValue();
        };
        knobRoot.setTooltip("Root MIDI note played at original pitch (double-click to reset C4)");

        knobSus.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(juce::roundToInt(v * 100.0)) + "%";
        };
        knobCurve.textFromValueFunction = [](double v) -> juce::String {
            return (v >= 0.0 ? "+" : "") + juce::String(v, 2);
        };
        knobCurve.setTooltip("ADSR segment curvature (-1 Log / 0 Lin / +1 Exp)");

        knobRoot.updateText();
        knobSus.updateText();
        knobCurve.updateText();

        btnAutoRoot.setTooltip("Detect root MIDI note once (prefers custom Tonal, else FullMix; filename key / YIN)");
        btnAutoRoot.onClick = [this]
        {
            juce::String srcTag;
            const auto res = processor.analyzeSamplerRootNote(&srcTag);
            if (res.rootNote >= 0)
            {
                const int clamped = juce::jlimit(24, 96, res.rootNote);
                if (auto* p = processor.apvts.getParameter("samplerRootNote"))
                    p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(clamped)));
                const juce::String noteName = juce::MidiMessage::getMidiNoteName(clamped, true, true, 4);
                btnAutoRoot.triggerFeedback(noteName, OneShotActionButton::FeedbackKind::Success);
                btnAutoRoot.setTooltip("Detected Root: " + noteName
                                       + (srcTag.isNotEmpty() ? (" (" + srcTag) : " (")
                                       + ", " + juce::String(juce::roundToInt(res.confidence * 100.0f)) + "%)");
                knobRoot.updateText();
            }
            else
            {
                if (auto* p = processor.apvts.getParameter("samplerRootNote"))
                    p->setValueNotifyingHost(p->convertTo0to1(60.0f));
                knobRoot.updateText();
                btnAutoRoot.triggerFeedback("N/A", OneShotActionButton::FeedbackKind::Fail);
                btnAutoRoot.setTooltip("Pitch uncertain - reset Root to C4");
            }
        };
        addChildComponent(btnAutoRoot);

        // Phase 4: Sampler PITCH ENV & CROSSFADE LOOP コントロール
        samplerSubTabs.onTabChanged = [this](int) { syncFromProcessor(true); };
        addChildComponent(samplerSubTabs);

        setupSamplerKnob(knobPitchEnvAmt, lblPitchEnvAmt, "P.AMT", " st", AnatomyColors::peach,           "samplerPitchEnvAmt");
        setupSamplerKnob(knobPitchEnvDec, lblPitchEnvDec, "P.DEC", " ms", AnatomyColors::accentTonal,     "samplerPitchEnvDec");
        setupSamplerKnob(knobLoopStart,   lblLoopStart,   "L.STR", "",    AnatomyColors::sage,            "samplerLoopStart");
        setupSamplerKnob(knobLoopEnd,     lblLoopEnd,     "L.END", "",    AnatomyColors::accentTransient, "samplerLoopEnd");
        setupSamplerKnob(knobLoopXfade,   lblLoopXfade,   "XFADE", "",    AnatomyColors::accentFull,      "samplerLoopXfade");

        attachPitchEnvAmt = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerPitchEnvAmt", knobPitchEnvAmt);
        attachPitchEnvDec = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerPitchEnvDec", knobPitchEnvDec);
        attachLoopStart   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerLoopStart",   knobLoopStart);
        attachLoopEnd     = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerLoopEnd",     knobLoopEnd);
        attachLoopXfade   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "samplerLoopXfade",   knobLoopXfade);

        knobPitchEnvAmt.textFromValueFunction = [](double v) -> juce::String {
            return (v >= 0.0 ? "+" : "") + juce::String(v, 1) + "st";
        };
        knobLoopStart.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(v * 100.0, 1) + "%";
        };
        knobLoopEnd.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(v * 100.0, 1) + "%";
        };
        knobLoopXfade.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(juce::roundToInt(v * 100.0)) + "%";
        };
        knobPitchEnvAmt.updateText();
        knobLoopStart.updateText();
        knobLoopEnd.updateText();
        knobLoopXfade.updateText();

        lblLoop.setText("LOOP", juce::dontSendNotification);
        lblLoop.setFont(AnatomyColors::monoFont(8.4f, true));
        lblLoop.setJustificationType(juce::Justification::centred);
        lblLoop.setColour(juce::Label::textColourId, AnatomyColors::sage);
        addChildComponent(lblLoop);

        addChildComponent(btnLoopToggle);
        attachLoopOn = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.apvts, "samplerLoopOn", btnLoopToggle);
        btnLoopToggle.onClick = [this] {
            btnLoopToggle.setButtonText(btnLoopToggle.getToggleState() ? "ON" : "OFF");
            syncFromProcessor(true);
        };

        syncFromProcessor(true);
    }

    ~SeparationBar() override = default;

    void syncFromProcessor(bool force = false)
    {
        const bool hasRootSrc = processor.hasSamplerRootSource();
        if (btnAutoRoot.isEnabled() != hasRootSrc)
            btnAutoRoot.setEnabled(hasRootSrc);

        const int modeIdx = static_cast<int>(processor.getSeparationMode());
        const int sampModeIdx = processor.getSamplerStretchMode();
        const int sampPolyIdx = processor.getSamplerPolyMode();
        const auto profile = processor.getSeparationProfile();

        const float atk = processor.apvts.getRawParameterValue("samplerAtk")->load(std::memory_order_relaxed);
        const float dec = processor.apvts.getRawParameterValue("samplerDec")->load(std::memory_order_relaxed);
        const float sus = processor.apvts.getRawParameterValue("samplerSus")->load(std::memory_order_relaxed);
        const float rel = processor.apvts.getRawParameterValue("samplerRel")->load(std::memory_order_relaxed);
        const float crv = processor.apvts.getRawParameterValue("samplerCurve")->load(std::memory_order_relaxed);
        const float pAmt = processor.getSamplerPitchEnvAmt();
        const float pDec = processor.getSamplerPitchEnvDec();
        const bool  lpOn = processor.isSamplerLoopEnabled();
        const float lStr = processor.getSamplerLoopStart();
        const float lEnd = processor.getSamplerLoopEnd();
        const float lXf  = processor.getSamplerLoopXfade();
        const float rootV = processor.apvts.getRawParameterValue("samplerRootNote")->load(std::memory_order_relaxed);

        const bool modeChanged = (modeIdx != lastModeIndex)
                              || (sampModeIdx != lastSamplerModeIndex)
                              || (sampPolyIdx != lastSamplerPolyModeIndex)
                              || (static_cast<int>(processor.getLastSeparatedMode()) != lastSepSrcIndex);
        const bool adsrChanged = (modeIdx == static_cast<int>(SeparationMode::Sampler))
            && (std::abs(atk - lastAtk) > 0.1f || std::abs(dec - lastDec) > 0.1f
                || std::abs(sus - lastSus) > 0.005f || std::abs(rel - lastRel) > 0.1f
                || std::abs(crv - lastCrv) > 0.005f
                || std::abs(pAmt - lastPAmt) > 0.05f || std::abs(pDec - lastPDec) > 0.5f
                || (lpOn != lastLoopOn) || std::abs(lStr - lastLStr) > 0.002f
                || std::abs(lEnd - lastLEnd) > 0.002f || std::abs(lXf - lastLXf) > 0.002f);
        const bool profileChanged = (profile.valid != lastProfile.valid)
            || (std::abs(profile.oneShotScore - lastProfile.oneShotScore) > 0.01f)
            || (std::abs(profile.polyphonicScore - lastProfile.polyphonicScore) > 0.01f)
            || (std::abs(profile.pitchSweepScore - lastProfile.pitchSweepScore) > 0.01f);

        if (!force && !modeChanged && !profileChanged && !adsrChanged)
            return;

        lastModeIndex = modeIdx;
        lastSamplerModeIndex = sampModeIdx;
        lastSamplerPolyModeIndex = sampPolyIdx;
        lastSepSrcIndex = static_cast<int>(processor.getLastSeparatedMode());
        lastProfile = profile;
        lastAtk = atk; lastDec = dec; lastSus = sus; lastRel = rel; lastCrv = crv;
        lastPAmt = pAmt; lastPDec = pDec; lastLoopOn = lpOn;
        lastLStr = lStr; lastLEnd = lEnd; lastLXf = lXf;

        const bool envDirty = (std::abs(rootV - 60.0f) > 0.1f) || (std::abs(atk - 2.0f) > 0.5f)
                           || (std::abs(dec - 250.0f) > 1.0f) || (std::abs(sus - 1.0f) > 0.01f)
                           || (std::abs(rel - 180.0f) > 1.0f) || (std::abs(crv) > 0.01f);
        const bool pnlDirty = (std::abs(pAmt) > 0.05f) || (std::abs(pDec - 40.0f) > 0.5f) || lpOn;
        samplerSubTabs.setTabDirtyFlags(envDirty, pnlDirty);
        btnLoopToggle.setButtonText(lpOn ? "ON" : "OFF");

        const bool isTime    = (modeIdx == static_cast<int>(SeparationMode::TimeDomain));
        const bool isHybrid  = (modeIdx == static_cast<int>(SeparationMode::Hybrid4D));
        const bool isSampler = (modeIdx == static_cast<int>(SeparationMode::Sampler));
        const bool showEnv   = isSampler && (samplerSubTabs.getActiveTab() == 0);
        const bool showPnl   = isSampler && (samplerSubTabs.getActiveTab() == 1);

        updateThemeColors();

        knobClickHold.setVisible(isTime);
        lblClickHold.setVisible(isTime);
        subClickHold.setVisible(isTime);
        knobSustainFade.setVisible(isTime);
        lblSustainFade.setVisible(isTime);
        subSustainFade.setVisible(isTime);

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

        btnSamplerRepitch.setVisible(isSampler);
        btnSamplerStretch.setVisible(isSampler);
        btnSamplerMono.setVisible(isSampler);
        btnSamplerPoly.setVisible(isSampler);
        samplerSubTabs.setVisible(isSampler);

        btnAutoRoot.setVisible(showEnv);
        for (auto* k : { &knobRoot, &knobAtk, &knobDec, &knobSus, &knobRel, &knobCurve }) k->setVisible(showEnv);
        for (auto* l : { &lblRoot, &lblAtk, &lblDec, &lblSus, &lblRel, &lblCurve }) l->setVisible(showEnv);

        btnLoopToggle.setVisible(showPnl);
        lblLoop.setVisible(showPnl);
        for (auto* k : { &knobPitchEnvAmt, &knobPitchEnvDec, &knobLoopStart, &knobLoopEnd, &knobLoopXfade }) k->setVisible(showPnl);
        for (auto* l : { &lblPitchEnvAmt, &lblPitchEnvDec, &lblLoopStart, &lblLoopEnd, &lblLoopXfade }) l->setVisible(showPnl);

        if (onLoopVisualChanged) onLoopVisualChanged();
        repaint();
    }

    std::function<void()> onLoopVisualChanged;

    void updateThemeColors()
    {
        const bool isTime    = (lastModeIndex == static_cast<int>(SeparationMode::TimeDomain));
        const bool isHybrid  = (lastModeIndex == static_cast<int>(SeparationMode::Hybrid4D));
        const bool isSampler = (lastModeIndex == static_cast<int>(SeparationMode::Sampler));
        const bool isStretch = (lastSamplerModeIndex == 1);
        const bool isPoly    = (lastSamplerPolyModeIndex == 1);
        const bool light     = AnatomyColors::isLight;

        auto applyModeBtnStyle = [light](juce::TextButton& b, bool active, juce::Colour accent)
        {
            b.setToggleState(active, juce::dontSendNotification);
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::scopeBg);
            b.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(light ? 0.22f : 0.28f));
            b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
            b.setColour(juce::TextButton::textColourOnId, AnatomyColors::emphasisColour(accent, 0.16f));
        };

        applyModeBtnStyle(btnModeTime,    isTime,    AnatomyColors::accentTransient);
        applyModeBtnStyle(btnModeHybrid,  isHybrid,  AnatomyColors::accentFull);
        applyModeBtnStyle(btnModeSampler, isSampler, AnatomyColors::sage);

        applyModeBtnStyle(btnSamplerRepitch, !isStretch, AnatomyColors::accentTransient);
        applyModeBtnStyle(btnSamplerStretch,  isStretch, AnatomyColors::sage);
        applyModeBtnStyle(btnSamplerMono,    !isPoly,    AnatomyColors::peach);
        applyModeBtnStyle(btnSamplerPoly,     isPoly,    AnatomyColors::accentFull);

        auto applyKnobColor = [](ValueKnob& k, juce::Label& l, juce::Label* s, juce::Colour accent)
        {
            k.setColour(juce::Slider::rotarySliderFillColourId, accent);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            l.setColour(juce::Label::textColourId, AnatomyColors::emphasisColour(accent, 0.10f));
            if (s != nullptr) s->setColour(juce::Label::textColourId, AnatomyColors::textDim);
        };

        applyKnobColor(knobClickHold,   lblClickHold,   &subClickHold,   AnatomyColors::accentTransient);
        applyKnobColor(knobSustainFade, lblSustainFade, &subSustainFade, AnatomyColors::accentTonal);
        applyKnobColor(knobSplit,       lblSplit,       &subSplit,       AnatomyColors::accentTransient);
        applyKnobColor(knobFocus,       lblFocus,       &subFocus,       AnatomyColors::accentFull);
        applyKnobColor(knobNoise,       lblNoise,       &subNoise,       AnatomyColors::accentTonal);
        applyKnobColor(knobTight,       lblTight,       &subTight,       AnatomyColors::peach);

        applyKnobColor(knobRoot,  lblRoot,  nullptr, AnatomyColors::sage);
        applyKnobColor(knobAtk,   lblAtk,   nullptr, AnatomyColors::accentTransient);
        applyKnobColor(knobDec,   lblDec,   nullptr, AnatomyColors::accentFull);
        applyKnobColor(knobSus,   lblSus,   nullptr, AnatomyColors::peach);
        applyKnobColor(knobRel,   lblRel,   nullptr, AnatomyColors::accentTonal);
        applyKnobColor(knobCurve, lblCurve, nullptr, AnatomyColors::rose);
        applyKnobColor(knobPitchEnvAmt, lblPitchEnvAmt, nullptr, AnatomyColors::peach);
        applyKnobColor(knobPitchEnvDec, lblPitchEnvDec, nullptr, AnatomyColors::accentTonal);
        applyKnobColor(knobLoopStart,   lblLoopStart,   nullptr, AnatomyColors::sage);
        applyKnobColor(knobLoopEnd,     lblLoopEnd,     nullptr, AnatomyColors::accentTransient);
        applyKnobColor(knobLoopXfade,   lblLoopXfade,   nullptr, AnatomyColors::accentFull);
        lblLoop.setColour(juce::Label::textColourId, AnatomyColors::emphasisColour(AnatomyColors::sage, 0.10f));
        samplerSubTabs.repaint();
        btnLoopToggle.repaint();

        btnAutoRoot.repaint();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        const bool isTime    = (lastModeIndex == static_cast<int>(SeparationMode::TimeDomain));
        const bool isHybrid  = (lastModeIndex == static_cast<int>(SeparationMode::Hybrid4D));
        const bool isSampler = (lastModeIndex == static_cast<int>(SeparationMode::Sampler));

        const juce::Colour modeAccent = isSampler ? AnatomyColors::sage
                                      : (isHybrid ? AnatomyColors::accentFull : AnatomyColors::accentTransient);

        AnatomyDraw::drawChassisPanel(g, bounds, modeAccent, false, 6.0f);

        // 左端アクセントバー
        g.setColour(modeAccent.withAlpha(0.90f));
        g.fillRoundedRectangle(1.0f, 8.0f, 2.5f, bounds.getHeight() - 16.0f, 1.0f);

        // 左セクションタイトル + 稼働 LED
        g.setColour(modeAccent);
        g.fillEllipse(12.0f, 8.5f, 5.0f, 5.0f);
        g.setFont(AnatomyColors::monoFont(8.8f, true));
        g.setColour(AnatomyColors::emphasisColour(modeAccent, 0.12f));
        g.drawText(isSampler ? "SAMPLER ENGINE" : "SPLICE ENGINE", 21, 5, 134, 13, juce::Justification::centredLeft);

        g.setFont(AnatomyColors::monoFont(7.8f, false));
        const juce::String rightSub = isSampler
            ? (lastSepSrcIndex == static_cast<int>(SeparationMode::TimeDomain) ? "SRC: TIME" : "SRC: HYBRID")
            : (isHybrid ? "4D SPECTRAL" : "TIME DOMAIN");
        g.setColour(isSampler ? AnatomyColors::emphasisColour(
                                    lastSepSrcIndex == static_cast<int>(SeparationMode::TimeDomain)
                                        ? AnatomyColors::accentTransient : AnatomyColors::accentFull, 0.10f)
                              : AnatomyColors::textDim.withAlpha(0.82f));
        g.drawText(rightSub, 152, 5, 110, 13, juce::Justification::centredRight);

        // 3セグメントスイッチ背後のリセスド溝
        const juce::Rectangle<float> segWell(10.0f, 20.0f, 254.0f, 25.0f);
        AnatomyDraw::drawRecessedWell(g, segWell, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(segWell, 4.5f, 0.8f);

        // 下段表示
        if (isTime)
        {
            g.setFont(AnatomyColors::monoFont(8.2f, false));
            g.setColour(AnatomyColors::textDim.withAlpha(0.88f));
            g.drawText("COS2 CROSSFADE  //  PERFECT RECONSTRUCTION", 12, 50, 254, 14, juce::Justification::centredLeft, true);
        }
        else if (isHybrid)
        {
            if (lastProfile.valid)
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
                        g.setColour(col.withAlpha(0.92f));
                        g.fillRoundedRectangle(barX, barY, barW * clamped, 5.0f, 2.0f);
                    }

                    g.setColour(AnatomyColors::emphasisColour(col, 0.14f));
                    g.drawText(juce::String(juce::roundToInt(clamped * 100.0f)) + "%",
                               static_cast<int>(barX + barW) + 2, 50, 26, 14, juce::Justification::centredRight, false);
                };

                drawMiniGauge(12,  82, "1SH", lastProfile.oneShotScore,    AnatomyColors::accentTransient);
                drawMiniGauge(98,  82, "PLY", lastProfile.polyphonicScore, AnatomyColors::accentFull);
                drawMiniGauge(184, 82, "SWP", lastProfile.pitchSweepScore, AnatomyColors::peach);
            }
            else
            {
                g.setFont(AnatomyColors::monoFont(8.2f, false));
                g.setColour(AnatomyColors::textDim.withAlpha(0.84f));
                g.drawText("AUTO PROFILE: LOAD SAMPLE TO ANALYZE", 12, 50, 254, 14, juce::Justification::centredLeft, true);
            }
        }
        // Sampler モード時は下段左に btnSamplerRepitch / btnSamplerStretch を配置

        // 縦仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(274, 8, 1, getHeight() - 16);

        // Time モード時の右側計器補足ガイド
        if (isTime)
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

                g.setColour(AnatomyColors::emphasisColour(AnatomyColors::accentTransient, 0.10f));
                g.setFont(AnatomyColors::monoFont(8.8f, true));
                g.drawText("NULL-TEST PERFECT RECONSTRUCTION",
                           hintBox.toNearestInt().reduced(10, 4).removeFromTop(16),
                           juce::Justification::centredLeft, true);

                g.setColour(AnatomyColors::textDim.withAlpha(0.86f));
                g.setFont(AnatomyColors::monoFont(8.4f, false));
                g.drawText("Trans(t) + Tonal(t) == Original(t)  |  Sample-start split",
                           hintBox.toNearestInt().reduced(10, 4).removeFromBottom(16),
                           juce::Justification::centredLeft, true);
            }
        }

        // Sampler モード時のリアルタイムプレビュー (ENV CURVE または PITCH & LOOP)
        if (isSampler && adsrPreviewRect.getWidth() >= 100)
        {
            if (samplerSubTabs.getActiveTab() == 0)
                drawAdsrPreview(g, adsrPreviewRect.toFloat(), modeAccent);
            else
                drawPitchLoopPreview(g, adsrPreviewRect.toFloat(), modeAccent);
        }
    }

    void resized() override
    {
        // 3セグメントスイッチ [ TIME | HYBRID | SAMPLER ]
        btnModeTime.setBounds(12, 22, 68, 21);
        btnModeHybrid.setBounds(82, 22, 84, 21);
        btnModeSampler.setBounds(168, 22, 94, 21);

        // Sampler モード下段 [ REPITCH | STRETCH ]  [ MONO | POLY 12 ]
        btnSamplerRepitch.setBounds(12,  48, 66, 17);
        btnSamplerStretch.setBounds(80,  48, 66, 17);
        btnSamplerMono.setBounds   (152, 48, 50, 17);
        btnSamplerPoly.setBounds   (204, 48, 60, 17);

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

        // Sampler [ENV|P&L] 縦サブタブ (縦仕切り線 x=274 から 8px 空けて配置) + コンパクト 6 スロット + 右側プレビュー
        samplerSubTabs.setBounds(282, 9, 34, 52);
        const int sampAreaX = 322;
        const int sampAreaW = getWidth() - sampAreaX - 10;
        const int numSampKnobs = 6;
        const int minPreviewW = (sampAreaW >= 540) ? 140 : 0;
        const int knobTotalW = std::min(sampAreaW - minPreviewW - (minPreviewW > 0 ? 10 : 0), 490);
        const int slotW = std::max(62, knobTotalW / numSampKnobs);

        ValueKnob* sKnobs[6] = { &knobRoot, &knobAtk, &knobDec, &knobSus, &knobRel, &knobCurve };
        juce::Label* sLbls[6] = { &lblRoot, &lblAtk, &lblDec, &lblSus, &lblRel, &lblCurve };
        for (int i = 0; i < numSampKnobs; ++i)
        {
            const int sx = sampAreaX + i * slotW;
            if (i == 0)
            {
                lblRoot.setBounds(sx, 3, slotW - 36, 11);
                btnAutoRoot.setBounds(sx + slotW - 35, 2, 34, 13);
            }
            else
            {
                sLbls[i]->setBounds(sx, 3, slotW, 11);
            }
            sKnobs[i]->setBounds(sx + (slotW - 62) / 2, 13, 62, 54);
        }

        // P&L タブ 6 スロット: [ P.AMT | P.DEC | LOOP | L.STR | L.END | XFADE ]
        auto placePnlKnob = [&](ValueKnob& k, juce::Label& l, int idx) {
            const int sx = sampAreaX + idx * slotW;
            l.setBounds(sx, 3, slotW, 11);
            k.setBounds(sx + (slotW - 62) / 2, 13, 62, 54);
        };
        placePnlKnob(knobPitchEnvAmt, lblPitchEnvAmt, 0);
        placePnlKnob(knobPitchEnvDec, lblPitchEnvDec, 1);
        {
            const int sx = sampAreaX + 2 * slotW;
            lblLoop.setBounds(sx, 3, slotW, 11);
            btnLoopToggle.setBounds(sx + (slotW - 44) / 2, 24, 44, 24);
        }
        placePnlKnob(knobLoopStart, lblLoopStart, 3);
        placePnlKnob(knobLoopEnd,   lblLoopEnd,   4);
        placePnlKnob(knobLoopXfade, lblLoopXfade, 5);

        const int prevX = sampAreaX + numSampKnobs * slotW + 8;
        const int prevW = getWidth() - 12 - prevX;
        adsrPreviewRect = (prevW >= 100) ? juce::Rectangle<int>(prevX, 8, prevW, getHeight() - 16)
                                         : juce::Rectangle<int>();
    }

private:
    void drawAdsrPreview(juce::Graphics& g, juce::Rectangle<float> box, juce::Colour accent) const
    {
        AnatomyDraw::drawRecessedWell(g, box, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(box.reduced(0.5f), 4.5f, 0.8f);
        AnatomyDraw::drawCornerReticles(g, box.reduced(3.0f), accent.withAlpha(0.35f), 4.0f);

        const auto plot = box.reduced(8.0f, 13.0f).withTrimmedBottom(-4.0f);
        if (plot.getWidth() < 40.0f || plot.getHeight() < 16.0f) return;

        // 上部ラベル
        g.setFont(AnatomyColors::monoFont(7.6f, true));
        g.setColour(AnatomyColors::textDim);
        g.drawText("ENV CURVE", static_cast<int>(box.getX()) + 6, static_cast<int>(box.getY()) + 1, 80, 11,
                   juce::Justification::centredLeft, false);

        g.setColour(AnatomyColors::emphasisColour(accent, 0.14f));
        const juce::String badge = juce::String(lastSamplerModeIndex == 1 ? "STRC " : "RPCH ")
                                 + (lastSamplerPolyModeIndex == 1 ? "P12" : "MONO");
        g.drawText(badge,
                   static_cast<int>(box.getRight()) - 68, static_cast<int>(box.getY()) + 1, 62, 11,
                   juce::Justification::centredRight, false);

        // 相対幅を計算 (対数圧縮で見やすく)
        const float wA = std::max(0.05f, std::log1p(lastAtk * 0.05f) * 0.28f);
        const float wD = std::max(0.10f, std::log1p(lastDec * 0.03f) * 0.30f);
        const float wS = 0.26f;
        const float wR = std::max(0.10f, std::log1p(lastRel * 0.03f) * 0.30f);
        const float sumW = wA + wD + wS + wR;

        const float x0 = plot.getX();
        const float xA = x0 + (wA / sumW) * plot.getWidth();
        const float xD = xA + (wD / sumW) * plot.getWidth();
        const float xS = xD + (wS / sumW) * plot.getWidth();
        const float xR = plot.getRight();

        const float yBtm = plot.getBottom();
        const float yTop = plot.getY() + 1.0f;
        const float h = yBtm - yTop;
        const float ySus = yBtm - juce::jlimit(0.0f, 1.0f, lastSus) * h;

        juce::Path curve, fill;
        curve.startNewSubPath(x0, yBtm);
        fill.startNewSubPath(x0, yBtm);

        constexpr int kSteps = 18;
        for (int i = 1; i <= kSteps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kSteps);
            const float px = x0 + (xA - x0) * t;
            const float py = yBtm - SamplerAdsr::shapeCurve(t, lastCrv) * h;
            curve.lineTo(px, py);
            fill.lineTo(px, py);
        }
        for (int i = 1; i <= kSteps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kSteps);
            const float px = xA + (xD - xA) * t;
            const float py = yTop + (ySus - yTop) * SamplerAdsr::shapeCurve(t, lastCrv);
            curve.lineTo(px, py);
            fill.lineTo(px, py);
        }
        curve.lineTo(xS, ySus);
        fill.lineTo(xS, ySus);
        for (int i = 1; i <= kSteps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kSteps);
            const float px = xS + (xR - xS) * t;
            const float py = ySus + (yBtm - ySus) * SamplerAdsr::shapeCurve(t, lastCrv);
            curve.lineTo(px, py);
            fill.lineTo(px, py);
        }
        fill.lineTo(xR, yBtm);
        fill.closeSubPath();

        g.setColour(accent.withAlpha(AnatomyColors::isLight ? 0.16f : 0.22f));
        g.fillPath(fill);

        g.setColour(accent.withAlpha(0.28f));
        g.strokePath(curve, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(AnatomyColors::emphasisColour(accent, 0.16f));
        g.strokePath(curve, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // 節点ドット
        const juce::Colour dotCol = AnatomyColors::isLight ? AnatomyColors::text : juce::Colours::white;
        for (auto pt : { juce::Point<float>(xA, yTop), juce::Point<float>(xD, ySus), juce::Point<float>(xS, ySus) })
        {
            g.setColour(accent);
            g.fillEllipse(pt.x - 2.3f, pt.y - 2.3f, 4.6f, 4.6f);
            g.setColour(dotCol);
            g.fillEllipse(pt.x - 1.0f, pt.y - 1.0f, 2.0f, 2.0f);
        }
    }

    void drawPitchLoopPreview(juce::Graphics& g, juce::Rectangle<float> box, juce::Colour accent) const
    {
        AnatomyDraw::drawRecessedWell(g, box, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(box.reduced(0.5f), 4.5f, 0.8f);
        AnatomyDraw::drawCornerReticles(g, box.reduced(3.0f), accent.withAlpha(0.35f), 4.0f);

        g.setFont(AnatomyColors::monoFont(7.6f, true));
        g.setColour(AnatomyColors::textDim);
        g.drawText("PITCH & LOOP", static_cast<int>(box.getX()) + 6, static_cast<int>(box.getY()) + 1, 90, 11,
                   juce::Justification::centredLeft, false);

        g.setColour(lastLoopOn ? AnatomyColors::emphasisColour(accent, 0.14f) : AnatomyColors::textDim);
        g.drawText(lastLoopOn ? "LOOP ON" : "1-SHOT",
                   static_cast<int>(box.getRight()) - 60, static_cast<int>(box.getY()) + 1, 54, 11,
                   juce::Justification::centredRight, false);

        // 上半分: Pitch Envelope カーブ
        const auto pRect = juce::Rectangle<float>(box.getX() + 8.0f, box.getY() + 14.0f, box.getWidth() - 16.0f, 16.0f);
        const float midY = pRect.getCentreY();
        g.setColour(AnatomyColors::grid);
        g.drawHorizontalLine(static_cast<int>(midY), pRect.getX(), pRect.getRight());
        {
            juce::Path p;
            const float normAmt = juce::jlimit(-1.0f, 1.0f, lastPAmt / 48.0f);
            const float decFrac = juce::jlimit(0.08f, 1.0f, static_cast<float>(std::log1p(lastPDec * 0.04f) / std::log1p(40.0f)));
            constexpr int kN = 20;
            for (int i = 0; i <= kN; ++i)
            {
                const float t = static_cast<float>(i) / static_cast<float>(kN);
                const float px = pRect.getX() + t * pRect.getWidth();
                const float py = midY - normAmt * std::exp(-t * 3.5f / decFrac) * (pRect.getHeight() * 0.45f);
                if (i == 0) p.startNewSubPath(px, py); else p.lineTo(px, py);
            }
            g.setColour(AnatomyColors::peach);
            g.strokePath(p, juce::PathStrokeType(1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // 下半分: Loop 区間バー + Crossfade ランプ
        const auto lRect = juce::Rectangle<float>(box.getX() + 8.0f, box.getBottom() - 18.0f, box.getWidth() - 16.0f, 11.0f);
        g.setColour(AnatomyColors::knobTrack.withAlpha(0.55f));
        g.fillRoundedRectangle(lRect, 2.5f);
        if (lastLoopOn)
        {
            const float ls = juce::jlimit(0.0f, 0.998f, lastLStr);
            const float le = juce::jlimit(ls + 0.002f, 1.0f, lastLEnd);
            const float lx0 = lRect.getX() + ls * lRect.getWidth();
            const float lx1 = lRect.getX() + le * lRect.getWidth();
            g.setColour(accent.withAlpha(AnatomyColors::isLight ? 0.35f : 0.42f));
            g.fillRoundedRectangle(lx0, lRect.getY(), lx1 - lx0, lRect.getHeight(), 2.0f);

            const float xfW = std::min((lx1 - lx0) * 0.5f, (lx1 - lx0) * juce::jlimit(0.0f, 0.45f, lastLXf));
            if (xfW > 1.5f)
            {
                juce::Path xf;
                xf.startNewSubPath(lx1 - xfW, lRect.getY());
                xf.lineTo(lx1, lRect.getBottom());
                g.setColour(AnatomyColors::accentFull);
                g.strokePath(xf, juce::PathStrokeType(1.1f));
            }
            g.setColour(AnatomyColors::emphasisColour(accent, 0.16f));
            g.drawRect(lx0, lRect.getY(), std::max(2.0f, lx1 - lx0), lRect.getHeight(), 1.0f);
        }
    }

    AnatomyAudioProcessor& processor;

    juce::TextButton btnModeTime;
    juce::TextButton btnModeHybrid;
    juce::TextButton btnModeSampler;

    juce::TextButton btnSamplerRepitch;
    juce::TextButton btnSamplerStretch;
    juce::TextButton btnSamplerMono;
    juce::TextButton btnSamplerPoly;
    OneShotActionButton btnAutoRoot{ "AUTO", [] { return AnatomyColors::sage; } };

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

    ValueKnob knobRoot, knobAtk, knobDec, knobSus, knobRel, knobCurve;
    juce::Label lblRoot, lblAtk, lblDec, lblSus, lblRel, lblCurve;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachRoot;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachAtk;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachDec;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachSus;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachRel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachCurve;

    LaneSubTabBar samplerSubTabs{ [] { return AnatomyColors::sage; }, true, "ENV", "P&L" };
    ValueKnob knobPitchEnvAmt, knobPitchEnvDec, knobLoopStart, knobLoopEnd, knobLoopXfade;
    juce::Label lblPitchEnvAmt, lblPitchEnvDec, lblLoop, lblLoopStart, lblLoopEnd, lblLoopXfade;
    CompactModeButton btnLoopToggle{ "OFF", [] { return AnatomyColors::sage; }, "Enable equal-power crossfade loop in Sampler mode" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPitchEnvAmt, attachPitchEnvDec, attachLoopStart, attachLoopEnd, attachLoopXfade;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachLoopOn;

    juce::Rectangle<int> adsrPreviewRect;

    int lastModeIndex = -1;
    int lastSamplerModeIndex = -1;
    int lastSamplerPolyModeIndex = -1;
    int lastSepSrcIndex = -1;
    float lastAtk = 2.0f, lastDec = 250.0f, lastSus = 1.0f, lastRel = 180.0f, lastCrv = 0.0f;
    float lastPAmt = 0.0f, lastPDec = 40.0f, lastLStr = 0.2f, lastLEnd = 0.7f, lastLXf = 0.05f;
    bool  lastLoopOn = false;
    SeparationProfile lastProfile;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SeparationBar)
};
