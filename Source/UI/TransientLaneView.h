// ==========================================
// File: TransientLaneView.h
// ANATOMY 3段目 左側: Transient レーンビュー (幅50%)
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

class TransientLaneView final : public juce::Component,
                                public juce::FileDragAndDropTarget
{
public:
    TransientLaneView(AnatomyAudioProcessor& p) : processor(p)
    {
        formatManager.registerBasicFormats();

        // 波形設定
        waveform.setLaneProperties(p, 1);
        waveform.onFocusClicked = [this] { if (onSelectLane) onSelectLane(); };
        addAndMakeVisible(waveform);

        // ボタン類
        auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, c);
        };

        styleBtn(browseBtn, AnatomyColors::accentTransient);
        styleBtn(dirBtn,    AnatomyColors::accentTransient);
        styleBtn(rndBtn,    AnatomyColors::accentTransient);
        styleBtn(resetBtn,  AnatomyColors::textDim);

        auto sName = processor.getCustomSampleName(1);
        browseBtn.setButtonText(sName.isNotEmpty() ? sName : "BROWSE");
        browseBtn.setTooltip("Open Smart Sample Browser (Transient priority)");
        browseBtn.onClick = [this] {
            if (onBrowseRequested) onBrowseRequested();
            else openBrowser();
        };
        addAndMakeVisible(browseBtn);

        refreshFolderIndicators();
        dirBtn.setTooltip("Manage shared sample folders & Random tag filter");
        dirBtn.onClick = [this] { openFolderMenu(); };
        addAndMakeVisible(dirBtn);

        rndBtn.onClick = [this] { loadRandomSample(); };
        rndBtn.onRightClick = [this] { loadPreviousRandomSample(); };
        addAndMakeVisible(rndBtn);

        prevBtn.onClick = [this] { navigateSample(false); };
        nextBtn.onClick = [this] { navigateSample(true); };
        addAndMakeVisible(prevBtn);
        addAndMakeVisible(nextBtn);

        resetBtn.setButtonText("RESET");
        resetBtn.onClick = [this] {
            processor.clearCustomSampleFromUI(1);
            processor.setCustomSampleName(1, {});
            browseBtn.setButtonText("BROWSE");
            processor.setFadeFromUI(1, 0.0f, 0.0f, 0.0f, 0.0f);
            float durationMs = processor.transEndOffsetMs;
            waveform.setOffsets(0.0f, durationMs, processor.getFileSampleRate());
            waveform.setFade(0.0f, 0.0f, 0.0f, 0.0f);
            pendingAutoFit = true;
            if (onSampleChanged) onSampleChanged();
        };
        addAndMakeVisible(resetBtn);

        // D&D対応 EXPORT ボタン
        exportBtn.setFileGenerator([this] { return processor.createTemporaryWavForExport(1); });
        addAndMakeVisible(exportBtn);

        // SOLO ボタン
        soloToggle.onClick = [this] {
            processor.setLaneSolo(1, soloToggle.getToggleState());
            if (onSoloChanged) onSoloChanged();
        };
        addAndMakeVisible(soloToggle);

        // SNAP ボタン (ゼロクロス吸着 ON/OFF)
        snapToggle.setToggleState(true, juce::dontSendNotification);
        snapToggle.onClick = [this] {
            waveform.setSnapEnabled(snapToggle.getToggleState());
        };
        addAndMakeVisible(snapToggle);

        // ノブ設定 (2基: PITCH, GAIN — 分離パラメータは上段 SeparationBar へ統合)
        auto setupKnob = [this](ValueKnob& k, juce::Label& l, const juce::String& text, juce::Colour c) {
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 58, 14);
            k.setColour(juce::Slider::rotarySliderFillColourId, c);
            k.setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
            k.setPopupDisplayEnabled(true, true, this);
            addAndMakeVisible(k);

            l.setText(text, juce::dontSendNotification);
            l.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
            l.setJustificationType(juce::Justification::centred);
            l.setColour(juce::Label::textColourId, c.withAlpha(0.9f));
            addAndMakeVisible(l);
        };

        setupKnob(knobPitch, lblPitch, "PITCH (st)", AnatomyColors::accentTransient);
        setupKnob(knobGain,  lblGain,  "GAIN (dB)",  AnatomyColors::accentTransient);

        attachPitch = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "transPitch", knobPitch);
        attachGain = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, "transMixGain", knobGain);

        addAndMakeVisible(pitchModeBtn);
        attachPitchMode = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
            processor.apvts, "transPitchMode", pitchModeBtn);
    }

    ~TransientLaneView() override = default;

    void setWaveBuffer(const juce::AudioBuffer<float>& buf, bool forceAutoFit = false)
    {
        const bool doFit = forceAutoFit || pendingAutoFit;
        pendingAutoFit = false;
        waveform.setBuffer(buf, doFit);
    }
    void requestAutoFit() noexcept { pendingAutoFit = true; }
    void setWaveOffsets(float s, float e, double sr) { waveform.setOffsets(s, e, sr); }
    void setWaveFade(float inMs, float outMs, float inTension, float outTension) { waveform.setFade(inMs, outMs, inTension, outTension); }

    void updateSoloState()
    {
        soloToggle.setToggleState(processor.isLaneSolo(1), juce::dontSendNotification);
    }

    void resetCustomSampleState()
    {
        browseBtn.setButtonText("BROWSE");
    }

    void loadSampleFile(const juce::File& file) { loadFile(file); }

    void refreshFolderIndicators()
    {
        updateDirButtonText();
        rndBtn.setTooltip(FolderMenuHelper::formatRndTooltip(processor.getSampleFolderManager(), 1));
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
        auto bounds = getLocalBounds().toFloat();

        // パネル背景
        g.setColour(AnatomyColors::panel);
        g.fillRoundedRectangle(bounds, 8.0f);

        // アクセント枠線
        g.setColour(isSelected ? AnatomyColors::accentTransient.withAlpha(0.85f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 8.0f, isSelected ? 1.5f : 1.0f);

        // ヘッダー部
        g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        g.setColour(AnatomyColors::accentTransient);
        g.drawText("TRANSIENT", 12, 6, 100, 20, juce::Justification::centredLeft);

        // ヘッダー下仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(10, 30, getWidth() - 20, 1);
    }

    void resized() override
    {
        // ヘッダーボタン: 右上 (BROWSE 54, DIR 44, RND 36, ◀ 24, ▶ 24, RESET 42, EXPORT 46, SOLO 52, SNAP 52)
        int gap = 3;
        int bx = getWidth() - 8;

        bx -= 52; snapToggle.setBounds(bx, 5, 52, 21);
        bx -= (gap + 52); soloToggle.setBounds(bx, 5, 52, 21);
        bx -= (gap + 46); exportBtn.setBounds(bx, 5, 46, 21);
        bx -= (gap + 42); resetBtn.setBounds(bx, 5, 42, 21);
        bx -= (gap + 24); nextBtn.setBounds(bx, 5, 24, 21);
        bx -= (gap + 24); prevBtn.setBounds(bx, 5, 24, 21);
        bx -= (gap + 36); rndBtn.setBounds(bx, 5, 36, 21);
        bx -= (gap + 44); dirBtn.setBounds(bx, 5, 44, 21);
        bx -= (gap + 54); browseBtn.setBounds(bx, 5, 54, 21);

        // 波形エリア
        waveform.setBounds(10, 36, getWidth() - 20, getHeight() - 120);

        // 下部ノブエリア (2基中央均等配置)
        int knobY = getHeight() - 80;
        int totalW = getWidth() - 20;
        int kw = totalW / 2;

        auto placeKnob = [&](ValueKnob& k, juce::Label& l, int index) {
            int x = 10 + index * kw;
            l.setBounds(x, knobY, kw, 14);
            k.setBounds(x + (kw - 56) / 2, knobY + 16, 56, 56);
        };

        placeKnob(knobPitch, lblPitch, 0);
        placeKnob(knobGain,  lblGain,  1);
        pitchModeBtn.setBounds(knobPitch.getRight() + 8, knobY + 30, 68, 22);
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
    std::function<void()> onSampleChanged;
    std::function<void()> onSoloChanged;
    std::function<void()> onBrowseRequested;
    std::function<void()> onFoldersChanged;

private:
    void openBrowser()
    {
        juce::File startDir;
        auto lastFile = processor.getLastLoadedFile(1);
        if (lastFile.existsAsFile())
            startDir = lastFile.getParentDirectory();
        else if (auto fullMixFile = processor.getLastLoadedFile(0); fullMixFile.existsAsFile())
            startDir = fullMixFile.getParentDirectory();
        else
            startDir = juce::File::getSpecialLocation(juce::File::userMusicDirectory);

        fileChooser = std::make_unique<juce::FileChooser>(
            "Select Audio Sample for Transient",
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
        if (processor.loadCustomSampleFileFromUI(1, file, formatManager, waveBuf, sr))
        {
            browseBtn.setButtonText(processor.getCustomSampleName(1));
            waveform.setOffsets(0.0f, static_cast<float>((waveBuf.getNumSamples() / sr) * 1000.0), sr);
            waveform.setBuffer(waveBuf, true);
            pendingAutoFit = true;
            if (onSelectLane) onSelectLane();
            if (onSampleChanged) onSampleChanged();
        }
    }

    void navigateSample(bool isNext)
    {
        auto file = processor.getNeighborAudioFile(1, isNext);
        if (file.existsAsFile())
            loadFile(file);
    }

    void updateDirButtonText()
    {
        dirBtn.setButtonText(FolderMenuHelper::formatDirButtonText(processor.getSampleFolderManager(), 1));
    }

    void openFolderMenu()
    {
        FolderMenuHelper::showFolderPopupMenu(
            this, &dirBtn, fileChooser, processor.getSampleFolderManager(),
            1, "TRANSIENT", processor.getLastLoadedFile(1),
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
            });
    }

    void loadRandomSample()
    {
        auto file = processor.getRandomAudioFile(1);
        if (file.existsAsFile())
        {
            loadFile(file);
            return;
        }
        // フォルダ未登録かつフォールバック不可時はフォルダ追加ダイアログを案内
        auto lastFile = processor.getLastLoadedFile(1);
        juce::File initDir = lastFile.existsAsFile() ? lastFile.getParentDirectory() : juce::File();
        FolderMenuHelper::launchAddFolderChooser(
            this, fileChooser, processor.getSampleFolderManager(),
            1, "TRANSIENT", initDir,
            [this] {
                refreshFolderIndicators();
                if (onFoldersChanged) onFoldersChanged();
                auto picked = processor.getRandomAudioFile(1);
                if (picked.existsAsFile()) loadFile(picked);
            });
    }

    void loadPreviousRandomSample()
    {
        auto prev = processor.getPreviousRandomAudioFile(1);
        if (prev.existsAsFile())
            loadFile(prev);
    }

    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;

    WaveformComponent waveform;

    juce::TextButton browseBtn;
    juce::TextButton dirBtn;
    RandomSampleButton rndBtn{ "RND" };
    ArrowNavButton prevBtn { false, [] { return AnatomyColors::accentTransient; } };
    ArrowNavButton nextBtn { true,  [] { return AnatomyColors::accentTransient; } };
    bool pendingAutoFit = false;
    juce::TextButton resetBtn;
    DragExportButton exportBtn{ "EXPORT", AnatomyColors::accentTransient };
    GlowToggle soloToggle{ "SOLO", AnatomyColors::accentTransient };
    GlowToggle snapToggle{ "SNAP", AnatomyColors::mint };

    ValueKnob knobPitch;
    ValueKnob knobGain;
    PitchModeToggle pitchModeBtn{ [] { return AnatomyColors::accentTransient; } };

    juce::Label lblPitch;
    juce::Label lblGain;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachPitch;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachGain;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachPitchMode;

    std::unique_ptr<juce::FileChooser> fileChooser;

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TransientLaneView)
};
