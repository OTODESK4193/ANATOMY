// ==========================================
// File: TonalLaneView.h
// ANATOMY 3段目 右側: Tonal レーンビュー (幅50%)
// [TONAL OFFSET] ノブ統合 ＆ 4基ノブ均等配置版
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

class TonalLaneView final : public juce::Component,
                            public juce::FileDragAndDropTarget
{
public:
    TonalLaneView(AnatomyAudioProcessor& p) : processor(p)
    {
        formatManager.registerBasicFormats();

        // 波形設定
        waveform.setLaneProperties(p, 2);
        waveform.onFocusClicked = [this] { if (onSelectLane) onSelectLane(); };
        waveform.onExpandRequested = [this] { if (onExpandRequested) onExpandRequested(); };
        addAndMakeVisible(waveform);

        // ボタン類
        auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, c);
        };

        styleBtn(browseBtn, AnatomyColors::accentTonal);
        styleBtn(dirBtn,    AnatomyColors::accentTonal);
        styleBtn(rndBtn,    AnatomyColors::accentTonal);
        styleBtn(resetBtn,  AnatomyColors::textDim);

        auto sName = processor.getCustomSampleName(2);
        browseBtn.setButtonText(sName.isNotEmpty() ? sName : "BROWSE");
        browseBtn.setTooltip("Open Smart Sample Browser (Tonal priority)");
        browseBtn.onClick = [this] {
            if (onBrowseRequested) onBrowseRequested();
            else openBrowser();
        };
        addAndMakeVisible(browseBtn);

        refreshFolderIndicators();
        dirBtn.setTooltip("Manage shared sample folders & Random tag filter");
        dirBtn.onClick = [this] { openFolderMenu(); };
        addAndMakeVisible(dirBtn);

        rndBtn.setAccentGetter([] { return AnatomyColors::accentTonal; });
        rndBtn.onClick = [this] { loadRandomSample(); };
        rndBtn.onRightClick = [this] { loadPreviousRandomSample(); };
        addAndMakeVisible(rndBtn);

        prevBtn.onClick = [this] { navigateSample(false); };
        nextBtn.onClick = [this] { navigateSample(true); };
        addAndMakeVisible(prevBtn);
        addAndMakeVisible(nextBtn);

        resetBtn.setButtonText("RST");
        resetBtn.setTooltip("Reset Tonal lane to separated original source");
        resetBtn.onClick = [this] {
            processor.clearCustomSampleFromUI(2);
            processor.setCustomSampleName(2, {});
            browseBtn.setButtonText("BROWSE");
            processor.setFadeFromUI(2, 0.0f, 0.0f, 0.0f, 0.0f);
            float durationMs = processor.tonalEndOffsetMs;
            waveform.setOffsets(0.0f, durationMs, processor.getFileSampleRate());
            waveform.setFade(0.0f, 0.0f, 0.0f, 0.0f);
            if (onSampleChanged) onSampleChanged();
        };
        addAndMakeVisible(resetBtn);

        // D&D対応 EXPORT ボタン
        exportBtn.setFileGenerator([this] { return processor.createTemporaryWavForExport(2); });
        addAndMakeVisible(exportBtn);

        // L / M / S (Lock / Mute / Solo) コンパクトボタングループ
        lockToggle.setToggleState(processor.isLaneLocked(2), juce::dontSendNotification);
        lockToggle.onClick = [this] {
            processor.setLaneLocked(2, lockToggle.getToggleState());
        };
        addAndMakeVisible(lockToggle);

        addAndMakeVisible(muteToggle);
        attachMute = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            processor.apvts, "tonalMute", muteToggle);

        soloToggle.onClick = [this] {
            processor.setLaneSolo(2, soloToggle.getToggleState());
            if (onSoloChanged) onSoloChanged();
        };
        addAndMakeVisible(soloToggle);

        // SNAP ボタン (ゼロクロス吸着 ON/OFF)
        snapToggle.setToggleState(true, juce::dontSendNotification);
        snapToggle.onClick = [this] {
            waveform.setSnapEnabled(snapToggle.getToggleState());
        };
        addAndMakeVisible(snapToggle);

        // ノブ設定 (4基: TONAL OFFSET, RELEASE, PITCH, GAIN)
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
            l.setFont(AnatomyColors::monoFont(8.8f, true));
            l.setJustificationType(juce::Justification::centred);
            l.setColour(juce::Label::textColourId, c.withAlpha(0.92f));
            addAndMakeVisible(l);
        };

        setupKnob(knobTonalDelay, lblTonalDelay, "OFFSET",     AnatomyColors::accentTonal, "tonalDelay");
        setupKnob(knobRelease,    lblRelease,    "RELEASE",    AnatomyColors::accentTonal, "sustainRelease");
        setupKnob(knobPitch,      lblPitch,      "PITCH (st)", AnatomyColors::accentTonal, "tonalPitch");
        setupKnob(knobGain,       lblGain,       "GAIN (dB)",  AnatomyColors::accentTonal, "tonalMixGain");

        knobTonalDelay.setTextValueSuffix(" ms");

        attachTonalDelay = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "tonalDelay", knobTonalDelay);
        attachRelease = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "sustainRelease", knobRelease);
        attachPitch = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "tonalPitch", knobPitch);
        attachGain = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "tonalMixGain", knobGain);

        addAndMakeVisible(pitchModeBtn);
        attachPitchMode = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            processor.apvts, "tonalPitchMode", pitchModeBtn);

        // Phase 2: MIX タブ用コントロール (PAN / WIDTH / HPF / LPF / REV / Ø)
        setupKnob(knobPan,   lblPan,   "PAN",   AnatomyColors::accentTonal, "tonalPan");
        setupKnob(knobWidth, lblWidth, "WIDTH", AnatomyColors::accentTonal, "tonalWidth");
        setupKnob(knobHpf,   lblHpf,   "HPF",   AnatomyColors::accentTonal, "tonalHpf");
        setupKnob(knobLpf,   lblLpf,   "LPF",   AnatomyColors::accentTonal, "tonalLpf");
        attachPan   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalPan", knobPan);
        attachWidth = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalWidth", knobWidth);
        attachHpf   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalHpf", knobHpf);
        attachLpf   = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalLpf", knobLpf);
        AnatomyMixUi::applyMixKnobFormatters(knobPan, knobWidth, knobHpf, knobLpf);

        // Phase 3: Transient トリガー Auto-Duck (個別 Release)
        setupKnob(knobDuck,    lblDuck,    "DUCK",  AnatomyColors::accentTonal, "tonalDuck");
        setupKnob(knobDuckRel, lblDuckRel, "D.REL", AnatomyColors::accentTonal, "tonalDuckRel");
        for (auto* k : { &knobPan, &knobWidth, &knobHpf, &knobLpf, &knobDuck, &knobDuckRel })
            k->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 48, 12);
        attachDuck    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalDuck", knobDuck);
        attachDuckRel = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, "tonalDuckRel", knobDuckRel);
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
        attachRev   = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.apvts, "tonalReverse", revBtn);
        attachPhase = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(processor.apvts, "tonalPhaseInv", phaseBtn);

        subTabs.onTabChanged = [this](int) { applySubTabVisibility(); resized(); };
        addAndMakeVisible(subTabs);
        applySubTabVisibility();
    }

    ~TonalLaneView() override = default;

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
        styleBtn(browseBtn, AnatomyColors::accentTonal);
        styleBtn(dirBtn,    AnatomyColors::accentTonal);
        styleBtn(resetBtn,  AnatomyColors::textDim);
        for (auto* k : { &knobTonalDelay, &knobRelease, &knobPitch, &knobGain, &knobPan, &knobWidth, &knobHpf, &knobLpf, &knobDuck, &knobDuckRel })
        {
            k->setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::accentTonal);
            k->setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
        }
        for (auto* l : { &lblTonalDelay, &lblRelease, &lblPitch, &lblGain, &lblPan, &lblWidth, &lblHpf, &lblLpf, &lblDuck, &lblDuckRel })
            l->setColour(juce::Label::textColourId, AnatomyColors::accentTonal.withAlpha(0.92f));
        subTabs.repaint();
        revBtn.repaint();
        phaseBtn.repaint();
        waveform.invalidateCache();
        repaint();
    }

    void updateMixIndicators()
    {
        const float del   = processor.apvts.getRawParameterValue("tonalDelay")->load(std::memory_order_relaxed);
        const float rel   = processor.apvts.getRawParameterValue("sustainRelease")->load(std::memory_order_relaxed);
        const float pitch = processor.apvts.getRawParameterValue("tonalPitch")->load(std::memory_order_relaxed);
        const float gain  = processor.apvts.getRawParameterValue("tonalMixGain")->load(std::memory_order_relaxed);
        const float pMode = processor.apvts.getRawParameterValue("tonalPitchMode")->load(std::memory_order_relaxed);
        const bool mainDirty = (std::abs(del) > 0.1f) || (std::abs(rel - 500.0f) > 1.0f)
                            || (std::abs(pitch) > 0.01f) || (std::abs(gain) > 0.01f) || (pMode < 0.5f);
        const bool mixDirty  = processor.isLaneMixDirty(2);
        subTabs.setTabDirtyFlags(mainDirty, mixDirty);
    }

    void updateSoloState()
    {
        soloToggle.setToggleState(processor.isLaneSolo(2), juce::dontSendNotification);
        lockToggle.setToggleState(processor.isLaneLocked(2), juce::dontSendNotification);
    }

    void refreshCustomSampleLabel()
    {
        auto sName = processor.getCustomSampleName(2);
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
        rndBtn.setTooltip(FolderMenuHelper::formatRndTooltip(processor.getSampleFolderManager(), 2));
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
        AnatomyDraw::drawChassisPanel(g, bounds, AnatomyColors::accentTonal, isSelected, 6.0f);
        AnatomyDraw::drawChannelTag(g, 10, 5, "CH.04", "TONAL", AnatomyColors::accentTonal, isSelected);

        g.setColour(AnatomyColors::panelLine);
        if (nextBtn.getRight() + 3 < resetBtn.getX())
            g.fillRect(nextBtn.getRight() + 3, 8, 1, 15);
        if (exportBtn.getRight() + 3 < lockToggle.getX())
            g.fillRect(exportBtn.getRight() + 3, 8, 1, 15);

        g.fillRect(10, 30, getWidth() - 20, 1);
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

        const int bottomH = (getHeight() < 216) ? 74 : 78;
        waveform.setBounds(10, 35, getWidth() - 20, std::max(50, getHeight() - 35 - bottomH - 4));

        const int knobY = getHeight() - bottomH;
        const int tabW = 42;
        subTabs.setBounds(getWidth() - 8 - tabW, knobY + 14, tabW, 46);

        const int totalW = getWidth() - 20 - tabW - 8;
        const int knobSize = (getHeight() < 216 || totalW < 425) ? 50 : 56;
        const int lblH = (getHeight() < 216) ? 12 : 14;

        if (subTabs.getActiveTab() == 0)
        {
            const int kw = totalW / 4;
            auto placeKnob = [&](ValueKnob& k, juce::Label& l, int index) {
                const int x = 10 + index * kw;
                l.setBounds(x, knobY, kw, lblH);
                k.setBounds(x + (kw - knobSize) / 2, knobY + lblH + 1, knobSize, knobSize);
            };
            placeKnob(knobTonalDelay, lblTonalDelay, 0);
            placeKnob(knobRelease,    lblRelease,    1);
            {
                const int px = 10 + 2 * kw;
                const int btnW = (kw < 106) ? 42 : 48;
                const int knobX = px + std::max(0, (kw - knobSize - btnW - 4) / 2);
                lblPitch.setBounds(knobX - 4, knobY, knobSize + 8, lblH);
                knobPitch.setBounds(knobX, knobY + lblH + 1, knobSize, knobSize);
                pitchModeBtn.setBounds(knobPitch.getRight() + 3, knobY + lblH + (knobSize - 22) / 2, btnW, 22);
            }
            placeKnob(knobGain, lblGain, 3);
        }
        else
        {
            const int utilW = 42;
            const int knobBayW = totalW - utilW - 4;
            const int kw = knobBayW / 6;
            const int mkSize = std::min(knobSize, std::max(44, kw - 4));
            auto placeMix = [&](ValueKnob& k, juce::Label& l, int idx) {
                const int x = 10 + idx * kw;
                l.setBounds(x, knobY, kw, lblH);
                k.setBounds(x + (kw - mkSize) / 2, knobY + lblH + 1 + (knobSize - mkSize) / 2, mkSize, mkSize);
            };
            placeMix(knobPan,     lblPan,     0);
            placeMix(knobWidth,   lblWidth,   1);
            placeMix(knobHpf,     lblHpf,     2);
            placeMix(knobLpf,     lblLpf,     3);
            placeMix(knobDuck,    lblDuck,    4);
            placeMix(knobDuckRel, lblDuckRel, 5);

            const int ux = 10 + knobBayW + 2;
            revBtn.setBounds(ux, knobY + 14, utilW, 21);
            phaseBtn.setBounds(ux, knobY + 39, utilW, 21);
        }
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
        auto lastFile = processor.getLastLoadedFile(2);
        if (lastFile.existsAsFile())
            startDir = lastFile.getParentDirectory();
        else if (auto fullMixFile = processor.getLastLoadedFile(0); fullMixFile.existsAsFile())
            startDir = fullMixFile.getParentDirectory();
        else
            startDir = juce::File::getSpecialLocation(juce::File::userMusicDirectory);

        fileChooser = std::make_unique<juce::FileChooser>(
            "Select Audio Sample for Tonal",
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
        if (processor.loadCustomSampleFileFromUI(2, file, formatManager, waveBuf, sr))
        {
            browseBtn.setButtonText(processor.getCustomSampleName(2));
            waveform.setOffsets(0.0f, static_cast<float>((waveBuf.getNumSamples() / sr) * 1000.0), sr);
            waveform.setBuffer(waveBuf);
            if (onSelectLane) onSelectLane();
            if (onSampleChanged) onSampleChanged();
        }
    }

    void navigateSample(bool isNext)
    {
        auto file = processor.getNeighborAudioFile(2, isNext);
        if (file.existsAsFile())
            loadFile(file);
    }

    void updateDirButtonText()
    {
        dirBtn.setButtonText(FolderMenuHelper::formatDirButtonText(processor.getSampleFolderManager(), 2));
    }

    void openFolderMenu()
    {
        FolderMenuHelper::showFolderPopupMenu(
            this, &dirBtn, fileChooser, processor.getSampleFolderManager(),
            2, "TONAL", processor.getLastLoadedFile(2),
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
            });
    }

    void loadRandomSample()
    {
        auto file = processor.getRandomAudioFile(2);
        if (file.existsAsFile())
        {
            loadFile(file);
            return;
        }
        auto lastFile = processor.getLastLoadedFile(2);
        juce::File initDir = lastFile.existsAsFile() ? lastFile.getParentDirectory() : juce::File();
        FolderMenuHelper::launchAddFolderChooser(
            this, fileChooser, processor.getSampleFolderManager(),
            2, "TONAL", initDir,
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
                auto picked = processor.getRandomAudioFile(2);
                if (picked.existsAsFile()) loadFile(picked);
            });
    }

    void loadPreviousRandomSample()
    {
        auto prev = processor.getPreviousRandomAudioFile(2);
        if (prev.existsAsFile())
            loadFile(prev);
    }

    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;

    WaveformComponent waveform;

    juce::TextButton browseBtn;
    juce::TextButton dirBtn;
    RandomSampleButton rndBtn{ "RND" };
    ArrowNavButton prevBtn { false, [] { return AnatomyColors::accentTonal; } };
    ArrowNavButton nextBtn { true,  [] { return AnatomyColors::accentTonal; } };
    juce::TextButton resetBtn;
    DragExportButton exportBtn{ "EXP", [] { return AnatomyColors::accentTonal; } };
    CompactPillToggle lockToggle{ "L", [] { return AnatomyColors::peach; }, "Lock Tonal lane against MUTATE randomization" };
    CompactPillToggle muteToggle{ "M", [] { return AnatomyColors::rose; },  "Mute Tonal lane (overridden when Solo is active)" };
    CompactPillToggle soloToggle{ "S", [] { return AnatomyColors::accentTonal; }, "Solo Tonal lane" };
    GlowToggle snapToggle{ "SNAP", [] { return AnatomyColors::mint; }, GlowToggle::IconKind::ZeroCross };

    void applySubTabVisibility()
    {
        const bool isMain = (subTabs.getActiveTab() == 0);
        knobTonalDelay.setVisible(isMain); lblTonalDelay.setVisible(isMain);
        knobRelease.setVisible(isMain);    lblRelease.setVisible(isMain);
        knobPitch.setVisible(isMain);      lblPitch.setVisible(isMain);
        knobGain.setVisible(isMain);       lblGain.setVisible(isMain);
        pitchModeBtn.setVisible(isMain);

        knobPan.setVisible(!isMain);   lblPan.setVisible(!isMain);
        knobWidth.setVisible(!isMain); lblWidth.setVisible(!isMain);
        knobHpf.setVisible(!isMain);     lblHpf.setVisible(!isMain);
        knobLpf.setVisible(!isMain);     lblLpf.setVisible(!isMain);
        knobDuck.setVisible(!isMain);    lblDuck.setVisible(!isMain);
        knobDuckRel.setVisible(!isMain); lblDuckRel.setVisible(!isMain);
        revBtn.setVisible(!isMain);      phaseBtn.setVisible(!isMain);
    }

    ValueKnob knobTonalDelay;
    ValueKnob knobRelease;
    ValueKnob knobPitch;
    ValueKnob knobGain;
    PitchModeToggle pitchModeBtn{ [] { return AnatomyColors::accentTonal; } };

    ValueKnob knobPan, knobWidth, knobHpf, knobLpf, knobDuck, knobDuckRel;
    CompactModeButton revBtn  { "REV", [] { return AnatomyColors::accentTonal; }, "Reverse Tonal audio buffer" };
    CompactModeButton phaseBtn{ juce::String::fromUTF8("Ø"), [] { return AnatomyColors::accentTonal; }, "Invert Tonal polarity (180 deg)" };
    LaneSubTabBar subTabs{ [] { return AnatomyColors::accentTonal; }, true };

    juce::Label lblTonalDelay;
    juce::Label lblRelease;
    juce::Label lblPitch;
    juce::Label lblGain;
    juce::Label lblPan, lblWidth, lblHpf, lblLpf, lblDuck, lblDuckRel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachTonalDelay;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachRelease;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPitch;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachPitchMode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachMute;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPan, attachWidth, attachHpf, attachLpf, attachDuck, attachDuckRel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachRev, attachPhase;

    std::unique_ptr<juce::FileChooser> fileChooser;

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TonalLaneView)
};
