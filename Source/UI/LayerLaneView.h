// ==========================================
// File: LayerLaneView.h
// ANATOMY 3段目 左側: Layer レーンビュー (幅50%)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../PluginProcessor.h"
#include "WaveformComponent.h"
#include "ValueKnob.h"
#include "GlowToggle.h"
#include "DragExportButton.h"
#include "FolderMenuHelper.h"
#include "ColorPalette.h"
#include <functional>
#include <memory>

class LayerLaneView final : public juce::Component,
                            public juce::FileDragAndDropTarget
{
public:
    LayerLaneView(AnatomyAudioProcessor& p) : processor(p)
    {
        formatManager.registerBasicFormats();

        // 波形設定
        waveform.setLaneProperties(p, 3);
        waveform.onFocusClicked = [this] { if (onSelectLane) onSelectLane(); };
        waveform.onExpandRequested = [this] { if (onExpandRequested) onExpandRequested(); };
        addAndMakeVisible(waveform);

        // ボタン類
        auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, c);
        };

        styleBtn(browseBtn, AnatomyColors::peach);
        styleBtn(dirBtn,    AnatomyColors::peach);
        styleBtn(rndBtn,    AnatomyColors::peach);
        styleBtn(resetBtn,  AnatomyColors::textDim);

        auto sName = processor.getCustomSampleName(3);
        browseBtn.setButtonText(sName.isNotEmpty() ? sName : "BROWSE");
        browseBtn.setTooltip("Open Smart Sample Browser (Shared Library)");
        browseBtn.onClick = [this] {
            if (onBrowseRequested) onBrowseRequested();
            else openBrowser();
        };
        addAndMakeVisible(browseBtn);

        refreshFolderIndicators();
        dirBtn.setTooltip("Manage shared sample folders & Random tag filter");
        dirBtn.onClick = [this] { openFolderMenu(); };
        addAndMakeVisible(dirBtn);

        rndBtn.setAccentGetter([] { return AnatomyColors::peach; });
        rndBtn.onClick = [this] { loadRandomSample(); };
        rndBtn.onRightClick = [this] { loadPreviousRandomSample(); };
        addAndMakeVisible(rndBtn);

        prevBtn.onClick = [this] { navigateSample(false); };
        nextBtn.onClick = [this] { navigateSample(true); };
        addAndMakeVisible(prevBtn);
        addAndMakeVisible(nextBtn);

        resetBtn.setButtonText("RST");
        resetBtn.setTooltip("Clear Layer sample");
        resetBtn.onClick = [this] {
            processor.clearCustomSampleFromUI(3);
            processor.setCustomSampleName(3, {});
            browseBtn.setButtonText("BROWSE");
            processor.setFadeFromUI(3, 0.0f, 0.0f, 0.0f, 0.0f);
            float durationMs = processor.layerEndOffsetMs;
            waveform.setOffsets(0.0f, durationMs, processor.getFileSampleRate());
            waveform.setFade(0.0f, 0.0f, 0.0f, 0.0f);
            if (onSampleChanged) onSampleChanged();
        };
        addAndMakeVisible(resetBtn);

        // D&D対応 EXPORT ボタン
        exportBtn.setFileGenerator([this] { return processor.createTemporaryWavForExport(3); });
        addAndMakeVisible(exportBtn);

        // L / M / S (Lock / Mute / Solo) コンパクトボタングループ
        lockToggle.setToggleState(processor.isLaneLocked(3), juce::dontSendNotification);
        lockToggle.onClick = [this] {
            processor.setLaneLocked(3, lockToggle.getToggleState());
        };
        addAndMakeVisible(lockToggle);

        addAndMakeVisible(muteToggle);
        attachMute = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            processor.apvts, "layerMute", muteToggle);

        soloToggle.onClick = [this] {
            processor.setLaneSolo(3, soloToggle.getToggleState());
            if (onSoloChanged) onSoloChanged();
        };
        addAndMakeVisible(soloToggle);

        // SNAP ボタン (ゼロクロス吸着 ON/OFF)
        snapToggle.setToggleState(true, juce::dontSendNotification);
        snapToggle.onClick = [this] {
            waveform.setSnapEnabled(snapToggle.getToggleState());
        };
        addAndMakeVisible(snapToggle);

        // ノブ設定 (3基: OFFSET, PITCH, GAIN を右端に配置)
        auto setupKnob = [this](ValueKnob& k, juce::Label& l, const juce::String& text,
                                juce::Colour c, const juce::String& paramId) {
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 58, 14);
            k.setColour(juce::Slider::rotarySliderFillColourId, c);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            k.setPopupDisplayEnabled(true, true, this);
            k.bindDefaultFromParameter(processor.apvts.getParameter(paramId));
            addAndMakeVisible(k);

            l.setText(text, juce::dontSendNotification);
            l.setFont(AnatomyColors::monoFont(8.5f, true));
            l.setJustificationType(juce::Justification::centred);
            l.setColour(juce::Label::textColourId, c.withAlpha(0.92f));
            addAndMakeVisible(l);
        };

        setupKnob(knobOffset, lblOffset, "OFFSET", AnatomyColors::peach, "layerOffset");
        setupKnob(knobPitch,  lblPitch,  "PITCH",  AnatomyColors::peach, "layerPitch");
        setupKnob(knobGain,   lblGain,   "GAIN",   AnatomyColors::peach, "layerGain");

        attachOffset = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "layerOffset", knobOffset);
        attachPitch = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "layerPitch", knobPitch);
        attachGain = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "layerGain", knobGain);

        addAndMakeVisible(pitchModeBtn);
        attachPitchMode = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            processor.apvts, "layerPitchMode", pitchModeBtn);

        // Phase 2: MIX タブ用コントロール (PAN / WIDTH / HPF / LPF / REV / Ø)
        setupKnob(knobPan,   lblPan,   "PAN", AnatomyColors::peach, "layerPan");
        setupKnob(knobWidth, lblWidth, "WID", AnatomyColors::peach, "layerWidth");
        setupKnob(knobHpf,   lblHpf,   "HPF", AnatomyColors::peach, "layerHpf");
        setupKnob(knobLpf,   lblLpf,   "LPF", AnatomyColors::peach, "layerLpf");
        for (auto* k : { &knobPan, &knobWidth, &knobHpf, &knobLpf })
            k->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 46, 12);
        attachPan   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerPan", knobPan);
        attachWidth = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerWidth", knobWidth);
        attachHpf   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerHpf", knobHpf);
        attachLpf   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerLpf", knobLpf);
        AnatomyMixUi::applyMixKnobFormatters(knobPan, knobWidth, knobHpf, knobLpf);

        // Phase 3: Transient トリガー Auto-Duck (個別 Release)
        setupKnob(knobDuck,    lblDuck,    "DUCK",  AnatomyColors::peach, "layerDuck");
        setupKnob(knobDuckRel, lblDuckRel, "D.REL", AnatomyColors::peach, "layerDuckRel");
        for (auto* k : { &knobPan, &knobWidth, &knobHpf, &knobLpf, &knobDuck, &knobDuckRel })
            k->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 40, 12);
        attachDuck    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerDuck", knobDuck);
        attachDuckRel = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "layerDuckRel", knobDuckRel);
        knobDuck.textFromValueFunction = [](double v) -> juce::String {
            return (v <= 0.005) ? "OFF" : (juce::String(juce::roundToInt(v * 100.0)) + "%");
        };
        knobDuckRel.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(juce::roundToInt(v)) + "ms";
        };
        knobDuck.updateText();
        knobDuckRel.updateText();

        addAndMakeVisible(revBtn);
        addAndMakeVisible(phaseBtn);
        attachRev   = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.apvts, "layerReverse", revBtn);
        attachPhase = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.apvts, "layerPhaseInv", phaseBtn);

        matchBtn.setTooltip("Match Layer pitch once to Tonal / FullMix root key (YIN / filename)");
        matchBtn.onClick = [this] {
            float shiftSt = 0.0f;
            juce::String summary;
            if (processor.matchLayerPitchToReference(shiftSt, summary))
            {
                const juce::String txt = (shiftSt >= 0.0f ? "+" : "") + juce::String(shiftSt, 1) + "st";
                matchBtn.triggerFeedback(txt, OneShotActionButton::FeedbackKind::Success);
                matchBtn.setTooltip(summary);
                processor.offlineMixRenderer.triggerRender();
            }
            else
            {
                matchBtn.triggerFeedback("N/A", OneShotActionButton::FeedbackKind::Fail);
                matchBtn.setTooltip(summary);
                processor.offlineMixRenderer.triggerRender();
            }
        };
        addAndMakeVisible(matchBtn);
        matchBtn.setEnabled(processor.hasLayerMatchSource());

        subTabs.onTabChanged = [this](int) { applySubTabVisibility(); resized(); };
        addAndMakeVisible(subTabs);
        applySubTabVisibility();
    }

    ~LayerLaneView() override = default;

    void setWaveBuffer(const juce::AudioBuffer<float>& buf) { waveform.setBuffer(buf); }
    void setWaveOffsets(float s, float e, double sr) { waveform.setOffsets(s, e, sr); }
    void setWaveFade(float inMs, float outMs, float inTension, float outTension) { waveform.setFade(inMs, outMs, inTension, outTension); }
    void setPlayheadMs(float ms) noexcept { waveform.setPlayheadMs(ms); }
    void invalidateWaveformCache() noexcept { waveform.invalidateCache(); }
    void setSnapEnabled(bool on) { snapToggle.setToggleState(on, juce::dontSendNotification); waveform.setSnapEnabled(on); }
    bool isSnapEnabled() const noexcept { return snapToggle.getToggleState(); }
    void updateThemeColors()
    {
        auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, c);
        };
        styleBtn(browseBtn, AnatomyColors::peach);
        styleBtn(dirBtn,    AnatomyColors::peach);
        styleBtn(resetBtn,  AnatomyColors::textDim);
        for (auto* k : { &knobOffset, &knobPitch, &knobGain, &knobPan, &knobWidth, &knobHpf, &knobLpf, &knobDuck, &knobDuckRel })
        {
            k->setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::peach);
            k->setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
        }
        for (auto* l : { &lblOffset, &lblPitch, &lblGain, &lblPan, &lblWidth, &lblHpf, &lblLpf, &lblDuck, &lblDuckRel })
            l->setColour(juce::Label::textColourId, AnatomyColors::peach.withAlpha(0.92f));
        matchBtn.repaint();
        subTabs.repaint();
        revBtn.repaint();
        phaseBtn.repaint();
        waveform.invalidateCache();
        repaint();
    }

    void updateMixIndicators()
    {
        const float off   = processor.apvts.getRawParameterValue("layerOffset")->load(std::memory_order_relaxed);
        const float pitch = processor.apvts.getRawParameterValue("layerPitch")->load(std::memory_order_relaxed);
        const float gain  = processor.apvts.getRawParameterValue("layerGain")->load(std::memory_order_relaxed);
        const float pMode = processor.apvts.getRawParameterValue("layerPitchMode")->load(std::memory_order_relaxed);
        const bool mainDirty = (std::abs(off) > 0.1f) || (std::abs(pitch) > 0.01f) || (std::abs(gain) > 0.01f) || (pMode < 0.5f);
        const bool mixDirty  = processor.isLaneMixDirty(3);
        subTabs.setTabDirtyFlags(mainDirty, mixDirty);
        const bool canMatch = processor.hasLayerMatchSource();
        if (matchBtn.isEnabled() != canMatch)
            matchBtn.setEnabled(canMatch);
    }

    void updateSoloState()
    {
        soloToggle.setToggleState(processor.isLaneSolo(3), juce::dontSendNotification);
        lockToggle.setToggleState(processor.isLaneLocked(3), juce::dontSendNotification);
    }

    void refreshCustomSampleLabel()
    {
        auto sName = processor.getCustomSampleName(3);
        browseBtn.setButtonText(sName.isNotEmpty() ? sName : "BROWSE");
    }

    void resetCustomSampleState()
    {
        browseBtn.setButtonText("BROWSE");
    }

    void loadSampleFile(const juce::File& file) { loadFile(file); }

    void refreshFolderIndicators()
    {
        updateDirButtonText();
        rndBtn.setTooltip(FolderMenuHelper::formatRndTooltip(processor.getSampleFolderManager(), 3));
    }

    void setSelected(bool selected)
    {
        if (isSelected != selected)
        {
            isSelected = selected;
            waveform.setSelected(selected);
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        AnatomyDraw::drawChassisPanel(g, bounds, AnatomyColors::peach, isSelected, 6.0f);
        AnatomyDraw::drawChannelTag(g, 10, 5, "CH.02", "LAYER", AnatomyColors::peach, isSelected);

        g.setColour(AnatomyColors::panelLine);
        if (nextBtn.getRight() + 3 < resetBtn.getX())
            g.fillRect(nextBtn.getRight() + 3, 8, 1, 15);
        if (exportBtn.getRight() + 3 < lockToggle.getX())
            g.fillRect(exportBtn.getRight() + 3, 8, 1, 15);

        g.fillRect(10, 30, getWidth() - 20, 1);

        // REV/Ø トグルと MATCH ワンショットアクションボタン間のセパレーター
        if (phaseBtn.getRight() + 3 < matchBtn.getX())
            g.fillRect(phaseBtn.getRight() + 3, 35, 1, 12);
    }

    void resized() override
    {
        const int gIn = 2;
        const int gOut = 6;
        const bool tight = (getWidth() < 500);
        int bx = getWidth() - 8;

        bx -= 48; snapToggle.setBounds(bx, 5, 48, 21);
        bx -= (gIn + 20); soloToggle.setBounds(bx, 5, 20, 21);
        bx -= (1 + 20);   muteToggle.setBounds(bx, 5, 20, 21);
        bx -= (1 + 20);   lockToggle.setBounds(bx, 5, 20, 21);
        bx -= (gOut + 42); exportBtn.setBounds(bx, 5, 42, 21);
        bx -= (gIn + 30); resetBtn.setBounds(bx, 5, 30, 21);
        bx -= (gOut + 20); nextBtn.setBounds(bx, 5, 20, 21);
        bx -= (gIn + 20); prevBtn.setBounds(bx, 5, 20, 21);
        bx -= (gIn + 22); rndBtn.setBounds(bx, 5, 22, 21);
        bx -= (gIn + (tight ? 36 : 40)); dirBtn.setBounds(bx, 5, tight ? 36 : 40, 21);
        bx -= (gIn + (tight ? 46 : 54)); browseBtn.setBounds(bx, 5, tight ? 46 : 54, 21);

        const bool isMain = (subTabs.getActiveTab() == 0);
        const int bayW = isMain ? 206 : 264;
        const int bayX = getWidth() - bayW - 10;

        // 上段ユーティリティ行: [ REV | Ø ] | [ MATCH ]      [ MAIN | MIX ]
        const int utilY = 33;
        const int utilH = 16;
        revBtn.setBounds(bayX + 2, utilY, 32, utilH);
        phaseBtn.setBounds(bayX + 36, utilY, 22, utilH);
        matchBtn.setBounds(bayX + 65, utilY, 46, utilH);
        subTabs.setBounds(bayX + bayW - 78, utilY, 76, utilH);

        if (isMain)
        {
            const int knobSize = 50;
            const int knobGap = 10;
            const int startX = bayX + (bayW - (knobSize * 3 + knobGap * 2)) / 2;
            const int ky = 52;
            const int lblH = 11;

            lblOffset.setBounds(startX, ky, knobSize, lblH);
            knobOffset.setBounds(startX, ky + lblH, knobSize, knobSize);

            lblPitch.setBounds(startX + knobSize + knobGap, ky, knobSize, lblH);
            knobPitch.setBounds(startX + knobSize + knobGap, ky + lblH, knobSize, knobSize);
            pitchModeBtn.setBounds(knobPitch.getX() - 9, knobPitch.getBottom() + 1, 68, 17);

            lblGain.setBounds(startX + (knobSize + knobGap) * 2, ky, knobSize, lblH);
            knobGain.setBounds(startX + (knobSize + knobGap) * 2, ky + lblH, knobSize, knobSize);
        }
        else
        {
            const int kw = 42;
            const int kh = 54;
            const int kg = 2;
            const int ky = 58;
            const int lblH = 12;
            auto placeMix = [&](ValueKnob& k, juce::Label& l, int idx) {
                const int x = bayX + idx * (kw + kg);
                l.setBounds(x, ky, kw, lblH);
                k.setBounds(x, ky + lblH + 1, kw, kh);
            };
            placeMix(knobPan,     lblPan,     0);
            placeMix(knobWidth,   lblWidth,   1);
            placeMix(knobHpf,     lblHpf,     2);
            placeMix(knobLpf,     lblLpf,     3);
            placeMix(knobDuck,    lblDuck,    4);
            placeMix(knobDuckRel, lblDuckRel, 5);
        }

        const int waveW = std::max(120, bayX - 18);
        waveform.setBounds(10, 35, waveW, getHeight() - 43);
    }

    void mouseDown(const juce::MouseEvent&) override
    {
        if (onSelectLane) onSelectLane();
    }

    // --- FileDragAndDropTarget ---
    bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        if (files.size() != 1) return false;
        auto ext = juce::File(files[0]).getFileExtension().toLowerCase();
        return ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac" || ext == ".mp3";
    }

    void filesDropped(const juce::StringArray& files, int, int) override
    {
        if (files.size() >= 1) loadFile(juce::File(files[0]));
    }

    std::function<void()> onSelectLane;
    std::function<void()> onExpandRequested;
    std::function<void()> onSampleChanged;
    std::function<void()> onSoloChanged;
    std::function<void()> onBrowseRequested;
    std::function<void()> onFoldersChanged;

private:
    void openBrowser()
    {
        juce::File startDir;
        auto lastFile = processor.getLastLoadedFile(3);
        if (lastFile.existsAsFile())
            startDir = lastFile.getParentDirectory();
        else if (auto fullMixFile = processor.getLastLoadedFile(0); fullMixFile.existsAsFile())
            startDir = fullMixFile.getParentDirectory();
        else
            startDir = juce::File::getSpecialLocation(juce::File::userMusicDirectory);

        fileChooser = std::make_unique<juce::FileChooser>(
            "Select Audio Sample for Layer",
            startDir,
            "*.wav;*.aif;*.aiff;*.flac;*.mp3");

        fileChooser->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [this](const juce::FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file.existsAsFile())
                {
                    loadFile(file);
                }
            });
    }

    void loadFile(const juce::File& file)
    {
        juce::AudioBuffer<float> waveBuf;
        double sr = 44100.0;
        if (processor.loadCustomSampleFileFromUI(3, file, formatManager, waveBuf, sr))
        {
            browseBtn.setButtonText(processor.getCustomSampleName(3));
            waveform.setOffsets(0.0f, static_cast<float>((waveBuf.getNumSamples() / sr) * 1000.0), sr);
            waveform.setBuffer(waveBuf);
            if (onSelectLane) onSelectLane();
            if (onSampleChanged) onSampleChanged();
        }
    }

    void navigateSample(bool isNext)
    {
        auto file = processor.getNeighborAudioFile(3, isNext);
        if (file.existsAsFile())
            loadFile(file);
    }

    void updateDirButtonText()
    {
        dirBtn.setButtonText(FolderMenuHelper::formatDirButtonText(processor.getSampleFolderManager(), 3));
    }

    void openFolderMenu()
    {
        FolderMenuHelper::showFolderPopupMenu(
            this, &dirBtn, fileChooser, processor.getSampleFolderManager(),
            3, "LAYER", processor.getLastLoadedFile(3),
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
            });
    }

    void loadRandomSample()
    {
        auto file = processor.getRandomAudioFile(3);
        if (file.existsAsFile())
        {
            loadFile(file);
            return;
        }
        auto lastFile = processor.getLastLoadedFile(3);
        juce::File initDir = lastFile.existsAsFile() ? lastFile.getParentDirectory() : juce::File();
        FolderMenuHelper::launchAddFolderChooser(
            this, fileChooser, processor.getSampleFolderManager(),
            3, "LAYER", initDir,
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
                auto picked = processor.getRandomAudioFile(3);
                if (picked.existsAsFile()) loadFile(picked);
            });
    }

    void loadPreviousRandomSample()
    {
        auto prev = processor.getPreviousRandomAudioFile(3);
        if (prev.existsAsFile())
            loadFile(prev);
    }

    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;

    WaveformComponent waveform;

    juce::TextButton browseBtn;
    juce::TextButton dirBtn;
    RandomSampleButton rndBtn{ "RND" };
    ArrowNavButton prevBtn { false, [] { return AnatomyColors::peach; } };
    ArrowNavButton nextBtn { true,  [] { return AnatomyColors::peach; } };
    juce::TextButton resetBtn;
    DragExportButton exportBtn{ "EXP", [] { return AnatomyColors::peach; } };
    CompactPillToggle lockToggle{ "L", [] { return AnatomyColors::peach; }, "Lock Layer lane against MUTATE randomization" };
    CompactPillToggle muteToggle{ "M", [] { return AnatomyColors::rose; },  "Mute Layer lane (overridden when Solo is active)" };
    CompactPillToggle soloToggle{ "S", [] { return AnatomyColors::peach; }, "Solo Layer lane" };
    GlowToggle snapToggle{ "SNAP", [] { return AnatomyColors::mint; }, GlowToggle::IconKind::ZeroCross };

    void applySubTabVisibility()
    {
        const bool isMain = (subTabs.getActiveTab() == 0);
        knobOffset.setVisible(isMain); lblOffset.setVisible(isMain);
        knobPitch.setVisible(isMain);  lblPitch.setVisible(isMain);
        knobGain.setVisible(isMain);   lblGain.setVisible(isMain);
        pitchModeBtn.setVisible(isMain);

        knobPan.setVisible(!isMain);   lblPan.setVisible(!isMain);
        knobWidth.setVisible(!isMain); lblWidth.setVisible(!isMain);
        knobHpf.setVisible(!isMain);     lblHpf.setVisible(!isMain);
        knobLpf.setVisible(!isMain);     lblLpf.setVisible(!isMain);
        knobDuck.setVisible(!isMain);    lblDuck.setVisible(!isMain);
        knobDuckRel.setVisible(!isMain); lblDuckRel.setVisible(!isMain);
    }

    ValueKnob knobOffset;
    ValueKnob knobPitch;
    ValueKnob knobGain;
    PitchModeToggle pitchModeBtn{ [] { return AnatomyColors::peach; } };

    ValueKnob knobPan, knobWidth, knobHpf, knobLpf, knobDuck, knobDuckRel;
    CompactModeButton revBtn  { "REV", [] { return AnatomyColors::peach; }, "Reverse Layer audio buffer" };
    CompactModeButton phaseBtn{ juce::String::fromUTF8("Ø"), [] { return AnatomyColors::peach; }, "Invert Layer polarity (180 deg)" };
    OneShotActionButton matchBtn{ "MATCH", [] { return AnatomyColors::peach; } };
    LaneSubTabBar subTabs{ [] { return AnatomyColors::peach; }, false };

    juce::Label lblOffset;
    juce::Label lblPitch;
    juce::Label lblGain;
    juce::Label lblPan, lblWidth, lblHpf, lblLpf, lblDuck, lblDuckRel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachOffset;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPitch;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachPitchMode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachMute;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPan, attachWidth, attachHpf, attachLpf, attachDuck, attachDuckRel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachRev, attachPhase;

    std::unique_ptr<juce::FileChooser> fileChooser;

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LayerLaneView)
};
