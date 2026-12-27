// ==========================================
// File: FullMixLaneView.h
// ANATOMY 2段目 左側: CH.01 FULLMIX レーンビュー (Precision Acoustic Lab)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../PluginProcessor.h"
#include "WaveformComponent.h"
#include "GlowToggle.h"
#include "DragExportButton.h"
#include "ColorPalette.h"
#include <functional>

class FullMixLaneView final : public juce::Component,
                              public juce::FileDragAndDropTarget
{
public:
    FullMixLaneView(AnatomyAudioProcessor& p) : processor(p)
    {
        formatManager.registerBasicFormats();

        waveform.setLaneProperties(p, 0);
        waveform.onFocusClicked = [this] { if (onSelectLane) onSelectLane(); };
        waveform.onExpandRequested = [this] { if (onExpandRequested) onExpandRequested(); };
        addAndMakeVisible(waveform);

        beforeToggle.setToggleState(false, juce::dontSendNotification);
        beforeToggle.setTooltip("A/B Bypass: listen to unprocessed original source");
        beforeToggle.onClick = [this] {
            processor.beforeAfterBypasser.setBeforeStatus(beforeToggle.getToggleState());
            processor.offlineMixRenderer.triggerRender();
            if (onBeforeChanged) onBeforeChanged();
            repaint();
        };
        addAndMakeVisible(beforeToggle);

        exportBtn.setFileGenerator([this] {
            return processor.createTemporaryWavForExport(0);
        });
        addAndMakeVisible(exportBtn);

        snapToggle.setToggleState(true, juce::dontSendNotification);
        snapToggle.setTooltip("Zero-Crossing magnetic snap for Start/End markers (Hold Shift to override)");
        snapToggle.onClick = [this] {
            waveform.setSnapEnabled(snapToggle.getToggleState());
        };
        addAndMakeVisible(snapToggle);
    }

    ~FullMixLaneView() override = default;

    void setWaveBuffer(const juce::AudioBuffer<float>& buf) { waveform.setBuffer(buf); }
    void setWaveRatioData(const std::vector<float>& ratios) { waveform.setRatioData(ratios); }
    void setWaveOffsets(float s, float e, double sr) { waveform.setOffsets(s, e, sr); }
    void setWaveFade(float inMs, float outMs, float inTen, float outTen) { waveform.setFade(inMs, outMs, inTen, outTen); }
    void setPlayheadMs(float ms) noexcept { waveform.setPlayheadMs(ms); }
    void invalidateWaveformCache() noexcept { waveform.invalidateCache(); }
    void updateThemeColors() { waveform.invalidateCache(); repaint(); }
    void setSnapEnabled(bool on) { snapToggle.setToggleState(on, juce::dontSendNotification); waveform.setSnapEnabled(on); }
    bool isSnapEnabled() const noexcept { return snapToggle.getToggleState(); }

    void setSelected(bool selected)
    {
        if (isSelected != selected)
        {
            isSelected = selected;
            waveform.setSelected(selected);
            repaint();
        }
    }

    bool isBeforeActive() const noexcept { return beforeToggle.getToggleState(); }

    void resetBeforeState()
    {
        beforeToggle.setToggleState(false, juce::dontSendNotification);
        processor.beforeAfterBypasser.setBeforeStatus(false);
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        AnatomyDraw::drawChassisPanel(g, bounds, AnatomyColors::accentFull, isSelected, 6.0f);

        // CH.01 FULLMIX タグ
        AnatomyDraw::drawChannelTag(g, 10, 5, "CH.01", "FULLMIX", AnatomyColors::accentFull, isSelected);

        // 3色凡例マイクロインジケータ (幅に余裕がある時)
        if (getWidth() >= 470 && !beforeToggle.getToggleState())
        {
            auto drawDot = [&](int lx, juce::Colour col, const juce::String& lbl) {
                g.setColour(col);
                g.fillEllipse(static_cast<float>(lx), 12.5f, 5.0f, 5.0f);
                g.setFont(AnatomyColors::monoFont(8.0f, false));
                g.setColour(AnatomyColors::textDim.withAlpha(0.80f));
                g.drawText(lbl, lx + 7, 6, 30, 18, juce::Justification::centredLeft, false);
            };
            drawDot(144, AnatomyColors::accentTransient, "TRN");
            drawDot(180, AnatomyColors::peach,           "LYR");
            drawDot(216, AnatomyColors::accentTonal,     "TON");
        }

        // ヘッダーボタングループ間の微細仕切り線
        const int sepX = exportBtn.getRight() + 4;
        if (sepX > 200 && sepX < beforeToggle.getX())
        {
            g.setColour(AnatomyColors::panelLine);
            g.fillRect(sepX, 8, 1, 15);
        }

        // ヘッダー下仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(10, 30, getWidth() - 20, 1);
    }

    void resized() override
    {
        int bx = getWidth() - 8;

        bx -= 54; snapToggle.setBounds(bx, 5, 54, 21);
        bx -= (3 + 66); beforeToggle.setBounds(bx, 5, 66, 21);
        bx -= (9 + 64); exportBtn.setBounds(bx, 5, 64, 21);

        waveform.setBounds(10, 35, getWidth() - 20, getHeight() - 43);
    }

    void mouseDown(const juce::MouseEvent&) override
    {
        if (onSelectLane) onSelectLane();
    }

    bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        if (files.size() != 1) return false;
        auto ext = juce::File(files[0]).getFileExtension().toLowerCase();
        return ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".mp3" || ext == ".flac";
    }

    void filesDropped(const juce::StringArray& files, int, int) override
    {
        if (files.size() >= 1 && onFileDropped)
            onFileDropped(juce::File(files[0]));
    }

    std::function<void()> onSelectLane;
    std::function<void()> onExpandRequested;
    std::function<void()> onBeforeChanged;
    std::function<void(const juce::File&)> onFileDropped;

    WaveformComponent waveform;

private:
    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;

    DragExportButton exportBtn{ "EXPORT", [] { return AnatomyColors::accentFull; } };
    GlowToggle beforeToggle{ "BEFORE", [] { return AnatomyColors::accentFull; }, GlowToggle::IconKind::BypassAB };
    GlowToggle snapToggle{ "SNAP", [] { return AnatomyColors::mint; }, GlowToggle::IconKind::ZeroCross };

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FullMixLaneView)
};
