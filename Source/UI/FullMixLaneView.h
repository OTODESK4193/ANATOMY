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

        mutateBtn.setTooltip("MUTATE: Roll all unlocked lanes randomly (Right-click for options & Undo)");
        mutateBtn.onClick = [this] { if (onMutateRequested) onMutateRequested(); };
        mutateMenuListener = std::make_unique<MutateRightClickListener>([this] { showMutateMenu(); });
        mutateBtn.addMouseListener(mutateMenuListener.get(), false);
        addAndMakeVisible(mutateBtn);
        updateThemeColors();
    }

    ~FullMixLaneView() override
    {
        mutateBtn.removeMouseListener(mutateMenuListener.get());
        mutateMenuListener.reset();
    }

    void setWaveBuffer(const juce::AudioBuffer<float>& buf) { waveform.setBuffer(buf); }
    void setWaveRatioData(const std::vector<float>& ratios) { waveform.setRatioData(ratios); }
    void setWaveOffsets(float s, float e, double sr) { waveform.setOffsets(s, e, sr); }
    void setWaveFade(float inMs, float outMs, float inTen, float outTen) { waveform.setFade(inMs, outMs, inTen, outTen); }
    void setPlayheadMs(float ms) noexcept { waveform.setPlayheadMs(ms); }
    void invalidateWaveformCache() noexcept { waveform.invalidateCache(); }
    void updateThemeColors()
    {
        const juce::Colour bgCol = AnatomyColors::accentFull;
        mutateBtn.setColour(juce::TextButton::buttonColourId, bgCol.withAlpha(AnatomyColors::isLight ? 0.20f : 0.26f));
        mutateBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::emphasisColour(bgCol, 0.16f));
        waveform.invalidateCache();
        repaint();
    }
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

        // 3色凡例マイクロインジケータ (幅に余裕がある時のみ)
        if (getWidth() >= 515 && !beforeToggle.getToggleState())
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
        bx -= (6 + 60); mutateBtn.setBounds(bx, 5, 60, 21);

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
    std::function<void()> onMutateRequested;
    std::function<void()> onMutateUndoRequested;
    std::function<void(const juce::File&)> onFileDropped;

    bool mutateIncludePitch    = false;
    bool mutateIncludeOffset   = true;
    bool mutateIncludeFilter   = false;
    bool mutateIncludePanWidth = false;

    WaveformComponent waveform;

private:
    class MutateRightClickListener final : public juce::MouseListener
    {
    public:
        explicit MutateRightClickListener(std::function<void()> cb) : callback(std::move(cb)) {}
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.mods.isRightButtonDown() && callback) callback();
        }
        std::function<void()> callback;
    };

    void showMutateMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader("MUTATE OPTIONS");
        menu.addItem(1, "Undo Last Mutate", processor.hasMutateUndo());
        menu.addSeparator();
        menu.addItem(2, "Include Pitch (+/-4 st)", true, mutateIncludePitch);
        menu.addItem(3, "Include Offset",          true, mutateIncludeOffset);
        menu.addItem(4, "Include Filter (HPF/LPF)",true, mutateIncludeFilter);
        menu.addItem(5, "Include Pan / Width",     true, mutateIncludePanWidth);

        juce::Component::SafePointer<FullMixLaneView> safeThis(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&mutateBtn),
            [safeThis](int res) {
                if (safeThis == nullptr || res == 0) return;
                if (res == 1 && safeThis->onMutateUndoRequested) safeThis->onMutateUndoRequested();
                else if (res == 2) safeThis->mutateIncludePitch    = !safeThis->mutateIncludePitch;
                else if (res == 3) safeThis->mutateIncludeOffset   = !safeThis->mutateIncludeOffset;
                else if (res == 4) safeThis->mutateIncludeFilter   = !safeThis->mutateIncludeFilter;
                else if (res == 5) safeThis->mutateIncludePanWidth = !safeThis->mutateIncludePanWidth;
            });
    }

    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;

    juce::TextButton mutateBtn{ "MUTATE" };
    std::unique_ptr<juce::MouseListener> mutateMenuListener;
    DragExportButton exportBtn{ "EXPORT", [] { return AnatomyColors::accentFull; } };
    GlowToggle beforeToggle{ "BEFORE", [] { return AnatomyColors::accentFull; }, GlowToggle::IconKind::BypassAB };
    GlowToggle snapToggle{ "SNAP", [] { return AnatomyColors::mint; }, GlowToggle::IconKind::ZeroCross };

    bool isSelected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FullMixLaneView)
};
