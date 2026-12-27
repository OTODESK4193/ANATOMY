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
        for (auto* k : { &knobTonalDelay, &knobRelease, &knobPitch, &knobGain })
        {
            k->setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::accentTonal);
            k->setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
        }
        for (auto* l : { &lblTonalDelay, &lblRelease, &lblPitch, &lblGain })
            l->setColour(juce::Label::textColourId, AnatomyColors::accentTonal.withAlpha(0.92f));
        waveform.invalidateCache();
        repaint();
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

        waveform.setBounds(10, 35, getWidth() - 20, getHeight() - 118);

        int knobY = getHeight() - 78;
        int totalW = getWidth() - 20;
        int kw = totalW / 4;

        auto placeKnob = [&](ValueKnob& k, juce::Label& l, int index) {
            int x = 10 + index * kw;
            l.setBounds(x, knobY, kw, 14);
            k.setBounds(x + (kw - 56) / 2, knobY + 15, 56, 56);
        };

        placeKnob(knobTonalDelay, lblTonalDelay, 0);
        placeKnob(knobRelease,    lblRelease,    1);
        {
            const int px = 10 + 2 * kw;
            const int knobX = px + 6;
            lblPitch.setBounds(knobX - 4, knobY, 64, 14);
            knobPitch.setBounds(knobX, knobY + 15, 56, 56);
            pitchModeBtn.setBounds(knobPitch.getRight() + 4, knobY + 29, 56, 22);
        }
        placeKnob(knobGain,       lblGain,       3);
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

    ValueKnob knobTonalDelay;
    ValueKnob knobRelease;
    ValueKnob knobPitch;
    ValueKnob knobGain;
    PitchModeToggle pitchModeBtn{ [] { return AnatomyColors::accentTonal; } };

    juce::Label lblTonalDelay;
    juce::Label lblRelease;
    juce::Label lblPitch;
    juce::Label lblGain;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachTonalDelay;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachRelease;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPitch;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachPitchMode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachMute;

    std::unique_ptr<juce::FileChooser> fileChooser;

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TonalLaneView)
};
