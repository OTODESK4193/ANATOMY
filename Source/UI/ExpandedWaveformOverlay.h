// ==========================================
// File: ExpandedWaveformOverlay.h
// ANATOMY 拡大波形エディタ・オーバーレイ
// - 任意レーン (FullMix / Layer / Transient / Tonal) の波形をクリックして大画面編集
// - CLOSE ボタン & Esc キー & 外側背景クリックで閉じる
// - Start/End マーカー & MITOSIS 準拠アンカー相対 FADE / Tension / プレイヘッドを双方向同期
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../PluginProcessor.h"
#include "WaveformComponent.h"
#include "GlowToggle.h"
#include "DragExportButton.h"
#include "ColorPalette.h"
#include <functional>
#include <vector>

class ExpandedWaveformOverlay final : public juce::Component
{
public:
    explicit ExpandedWaveformOverlay(AnatomyAudioProcessor& p) : processor(p)
    {
        setWantsKeyboardFocus(true);

        waveform.setExpandedMode(true);
        waveform.setSelected(true);
        addAndMakeVisible(waveform);

        zoomOutBtn.setTooltip("Zoom out waveform");
        zoomOutBtn.onClick = [this] { waveform.setZoomFactor(waveform.getZoomFactor() * 0.65f); };
        addAndMakeVisible(zoomOutBtn);

        zoomInBtn.setTooltip("Zoom in waveform");
        zoomInBtn.onClick = [this] { waveform.setZoomFactor(waveform.getZoomFactor() * 1.55f); };
        addAndMakeVisible(zoomInBtn);

        fitBtn.setTooltip("Auto-fit active content range");
        fitBtn.onClick = [this] { waveform.fitContent(); };
        addAndMakeVisible(fitBtn);

        resetZoomBtn.setTooltip("Reset zoom to 1x (full waveform)");
        resetZoomBtn.onClick = [this] { waveform.resetZoom(); };
        addAndMakeVisible(resetZoomBtn);

        snapToggle.setToggleState(true, juce::dontSendNotification);
        snapToggle.setTooltip("Zero-Crossing magnetic snap (Hold Shift while dragging to bypass)");
        snapToggle.onClick = [this] {
            const bool on = snapToggle.getToggleState();
            waveform.setSnapEnabled(on);
            if (onSnapChanged) onSnapChanged(activeLaneIndex, on);
        };
        addAndMakeVisible(snapToggle);

        exportBtn.setFileGenerator([this] {
            return processor.createTemporaryWavForExport(activeLaneIndex);
        });
        addAndMakeVisible(exportBtn);

        closeBtn.setTooltip("Close expanded waveform view (Esc)");
        closeBtn.onClick = [this] { closeOverlay(); };
        addAndMakeVisible(closeBtn);

        styleThemeButtons();
        setVisible(false);
    }

    ~ExpandedWaveformOverlay() override = default;

    void openForLane(int laneIndex,
                     const juce::AudioBuffer<float>& buffer,
                     const std::vector<float>& ratios,
                     float startMs, float endMs, double sr,
                     float fadeInMs, float fadeOutMs, float fadeInTension, float fadeOutTension,
                     bool snapEnabled,
                     const juce::String& sampleName)
    {
        activeLaneIndex = juce::jlimit(0, 3, laneIndex);
        currentSampleName = sampleName;

        waveform.setLaneProperties(processor, activeLaneIndex);
        waveform.setSnapEnabled(snapEnabled);
        snapToggle.setToggleState(snapEnabled, juce::dontSendNotification);
        waveform.setOffsets(startMs, endMs, sr);
        waveform.setFade(fadeInMs, fadeOutMs, fadeInTension, fadeOutTension);
        waveform.setRatioData(ratios);
        waveform.setBuffer(buffer, true);

        lastSyncedBufferGen = 0;
        styleThemeButtons();
        setVisible(true);
        toFront(true);
        grabKeyboardFocus();
        resized();
        repaint();
    }

    void closeOverlay()
    {
        if (!isVisible()) return;
        setVisible(false);
        if (onClosed) onClosed();
    }

    bool isOpen() const noexcept { return isVisible(); }
    int getActiveLaneIndex() const noexcept { return activeLaneIndex; }

    void syncFromLiveState(const juce::AudioBuffer<float>* maybeUpdatedBuffer,
                           const std::vector<float>* maybeUpdatedRatios,
                           float startMs, float endMs, double sr,
                           float fadeInMs, float fadeOutMs, float fadeInTension, float fadeOutTension,
                           float playheadMs,
                           const juce::String& sampleName)
    {
        if (!isVisible()) return;

        currentSampleName = sampleName;
        if (maybeUpdatedRatios != nullptr)
            waveform.setRatioData(*maybeUpdatedRatios);
        if (maybeUpdatedBuffer != nullptr)
            waveform.setBuffer(*maybeUpdatedBuffer, false);

        waveform.setOffsets(startMs, endMs, sr);
        waveform.setFade(fadeInMs, fadeOutMs, fadeInTension, fadeOutTension);
        waveform.setPlayheadMs(playheadMs);

        // フッターのリアルタイムリードアウトのみ再描画
        const auto card = getCardBounds();
        repaint(card.getX(), card.getBottom() - 34, card.getWidth(), 34);
    }

    void updateThemeColors()
    {
        styleThemeButtons();
        waveform.invalidateCache();
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
    // 半透明バックドロップ
    g.fillAll(juce::Colours::black.withAlpha(AnatomyColors::isLight ? 0.44f : 0.72f));

        const auto card = getCardBounds().toFloat();
        const juce::Colour accent = getLaneAccent();

        // 本体シャーシパネル
        AnatomyDraw::drawChassisPanel(g, card, accent, true, 8.0f);

        // ヘッダー識別タグ
        AnatomyDraw::drawChannelTag(g, static_cast<int>(card.getX()) + 14, static_cast<int>(card.getY()) + 10,
                                    getChannelCode(), getLaneTitle(), accent, true);

        // サンプル名表示
        const int nameX = static_cast<int>(card.getX()) + 160;
        const int nameRight = zoomOutBtn.getX() - 12;
        if (nameRight > nameX + 40)
        {
            g.setFont(AnatomyColors::monoFont(10.0f, false));
            g.setColour(AnatomyColors::text.withAlpha(0.86f));
            g.drawText(currentSampleName.isNotEmpty() ? currentSampleName : "(No Sample)",
                       nameX, static_cast<int>(card.getY()) + 10, nameRight - nameX, 20,
                       juce::Justification::centredLeft, true);
        }

        // ヘッダー下仕切り線
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(static_cast<int>(card.getX()) + 12, static_cast<int>(card.getY()) + 39,
                   static_cast<int>(card.getWidth()) - 24, 1);

        // フッター下段のリアルタイム数値テレメトリ
        const int footY = static_cast<int>(card.getBottom()) - 29;
        float sMs = 0.0f, eMs = 0.0f, fiMs = 0.0f, foMs = 0.0f;
        waveform.getOffsetsAndFade(sMs, eMs, fiMs, foMs);
        const float lenMs = std::max(0.0f, eMs - sMs);

        g.setColour(AnatomyColors::panelLine);
        g.fillRect(static_cast<int>(card.getX()) + 12, footY - 4, static_cast<int>(card.getWidth()) - 24, 1);

        juce::String stats = "IN " + juce::String(sMs, 1) + "ms   OUT " + juce::String(eMs, 1)
                           + "ms   LEN " + juce::String(lenMs, 1) + "ms"
                           + "   FADE IN " + juce::String(fiMs, 1) + "ms   FADE OUT " + juce::String(foMs, 1) + "ms";

        g.setFont(AnatomyColors::monoFont(9.5f, true));
        g.setColour(AnatomyColors::emphasisColour(accent, 0.16f));
        g.drawText(stats, static_cast<int>(card.getX()) + 14, footY,
                   static_cast<int>(card.getWidth()) * 6 / 10, 22,
                   juce::Justification::centredLeft, true);

        g.setFont(AnatomyColors::monoFont(8.5f, false));
        g.setColour(AnatomyColors::textDim.withAlpha(0.80f));
        g.drawText("Drag Start/End: anchored fade  |  Shift: bypass snap  |  Wheel: zoom  |  Esc: close",
                   static_cast<int>(card.getX()) + 14, footY,
                   static_cast<int>(card.getWidth()) - 28, 22,
                   juce::Justification::centredRight, true);
    }

    void resized() override
    {
        const auto card = getCardBounds();
        const int btnY = card.getY() + 9;
        const int btnH = 23;
        int rx = card.getRight() - 12;

        rx -= 68; closeBtn.setBounds(rx, btnY, 68, btnH);
        rx -= (10 + 62); exportBtn.setBounds(rx, btnY, 62, btnH);
        rx -= (5 + 56); snapToggle.setBounds(rx, btnY, 56, btnH);
        rx -= (10 + 38); resetZoomBtn.setBounds(rx, btnY, 38, btnH);
        rx -= (4 + 38); fitBtn.setBounds(rx, btnY, 38, btnH);
        rx -= (4 + 26); zoomInBtn.setBounds(rx, btnY, 26, btnH);
        rx -= (3 + 26); zoomOutBtn.setBounds(rx, btnY, 26, btnH);

        waveform.setBounds(card.getX() + 14, card.getY() + 48,
                           card.getWidth() - 28, std::max(120, card.getHeight() - 88));
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!getCardBounds().contains(e.getPosition()))
            closeOverlay();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            closeOverlay();
            return true;
        }
        return false;
    }

    std::function<void(int, bool)> onSnapChanged;
    std::function<void()> onClosed;

private:
    juce::Rectangle<int> getCardBounds() const noexcept
    {
        return getLocalBounds().reduced(26, 36);
    }

    juce::Colour getLaneAccent() const noexcept
    {
        if (activeLaneIndex == 1) return AnatomyColors::accentTransient;
        if (activeLaneIndex == 2) return AnatomyColors::accentTonal;
        if (activeLaneIndex == 3) return AnatomyColors::peach;
        return AnatomyColors::accentFull;
    }

    juce::String getChannelCode() const noexcept
    {
        if (activeLaneIndex == 1) return "CH.03";
        if (activeLaneIndex == 2) return "CH.04";
        if (activeLaneIndex == 3) return "CH.02";
        return "CH.01";
    }

    juce::String getLaneTitle() const noexcept
    {
        if (activeLaneIndex == 1) return "TRANSIENT";
        if (activeLaneIndex == 2) return "TONAL";
        if (activeLaneIndex == 3) return "LAYER";
        return "FULLMIX";
    }

    void styleThemeButtons()
    {
        const juce::Colour accent = getLaneAccent();
        auto styleBtn = [](juce::TextButton& b, juce::Colour fg, juce::Colour bg) {
            b.setColour(juce::TextButton::buttonColourId, bg);
            b.setColour(juce::TextButton::textColourOffId, fg);
        };

        styleBtn(zoomOutBtn,   AnatomyColors::text, AnatomyColors::knobTrack);
        styleBtn(zoomInBtn,    AnatomyColors::text, AnatomyColors::knobTrack);
        styleBtn(fitBtn,       accent,              AnatomyColors::knobTrack);
        styleBtn(resetZoomBtn, AnatomyColors::textDim, AnatomyColors::knobTrack);
        styleBtn(closeBtn,     AnatomyColors::rose, AnatomyColors::knobTrack.brighter(0.08f));
        exportBtn.setAccentColour(accent);
    }

    AnatomyAudioProcessor& processor;
    int activeLaneIndex = 0;
    juce::String currentSampleName;
    uint64_t lastSyncedBufferGen = 0;

    WaveformComponent waveform;
    juce::TextButton zoomOutBtn   { "-" };
    juce::TextButton zoomInBtn    { "+" };
    juce::TextButton fitBtn       { "FIT" };
    juce::TextButton resetZoomBtn { "1:1" };
    GlowToggle snapToggle { "SNAP", [] { return AnatomyColors::mint; }, GlowToggle::IconKind::ZeroCross };
    DragExportButton exportBtn { "EXPORT", AnatomyColors::accentFull };
    juce::TextButton closeBtn { "CLOSE" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ExpandedWaveformOverlay)
};
