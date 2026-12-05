// ==========================================
// File: GlowToggle.h
// LED点灯式トグルボタン（ON時にアクセント色でグロー）
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ColorPalette.h"
#include <functional>

class GlowToggle : public juce::ToggleButton
{
public:
    GlowToggle(const juce::String& text, juce::Colour accentColour)
        : juce::ToggleButton(text), accent(accentColour) {}

    void setAccentColour(juce::Colour c) noexcept { accent = c; repaint(); }

    void paintButton(juce::Graphics& g, bool highlighted, bool /*down*/) override
    {
        const auto r = getLocalBounds().toFloat().reduced(1.0f);
        const bool on = getToggleState();

        // 背景
        g.setColour(on ? accent.withAlpha(0.20f)
                       : (highlighted ? AnatomyColors::knobTrack.brighter(0.15f) : AnatomyColors::knobTrack));
        g.fillRoundedRectangle(r, 4.0f);

        // 枠
        g.setColour(on ? accent.withAlpha(0.9f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(r, 4.0f, on ? 1.5f : 1.0f);

        // LEDインジケーター
        const float ledX = r.getX() + 9.0f;
        const float ledY = r.getCentreY();
        if (on)
        {
            g.setColour(accent.withAlpha(0.40f)); // グロー
            g.fillEllipse(ledX - 5.5f, ledY - 5.5f, 11.0f, 11.0f);
        }
        g.setColour(on ? accent : AnatomyColors::textDim.withAlpha(0.45f));
        g.fillEllipse(ledX - 2.8f, ledY - 2.8f, 5.6f, 5.6f);

        // テキスト
        g.setColour(on ? AnatomyColors::text : AnatomyColors::textDim);
        g.setFont(juce::Font(juce::FontOptions(10.0f, juce::Font::bold)));
        g.drawText(getButtonText(), (int)ledX + 7, 0, getWidth() - (int)ledX - 9, getHeight(),
                   juce::Justification::centredLeft);
    }

private:
    juce::Colour accent;
};

/**
 * PitchModeToggle (V1.3.7)
 * 各レーン (Transient / Tonal / Layer) の RESAMPLE <-> STRETCH (Signalsmith Stretch) 切替ピル。
 * false (0) = RESAMPLE (遅延0・速度連動リサンプリング)
 * true  (1) = STRETCH  (Signalsmith Stretch 時間維持ピッチシフト)
 */
class PitchModeToggle final : public juce::ToggleButton
{
public:
    explicit PitchModeToggle(std::function<juce::Colour()> accentGetter)
        : getAccent(std::move(accentGetter))
    {
        setTooltip("Pitch Mode: RESAMPLE (0-latency, punchy speed shift) / STRETCH (Signalsmith Stretch, preserves length)");
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool /*down*/) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.75f);
        const bool isStretch = getToggleState();
        const juce::Colour accent = getAccent ? getAccent() : AnatomyColors::mint;

        g.setColour(isStretch
            ? accent.withAlpha(highlighted ? 0.30f : 0.22f)
            : (highlighted ? AnatomyColors::knobTrack.brighter(0.18f) : AnatomyColors::knobTrack));
        g.fillRoundedRectangle(r, 4.0f);

        g.setColour(isStretch ? accent.withAlpha(0.90f) : AnatomyColors::panelLine.brighter(0.15f));
        g.drawRoundedRectangle(r, 4.0f, isStretch ? 1.3f : 1.0f);

        const float ledX = r.getX() + 7.5f;
        const float ledY = r.getCentreY();
        if (isStretch)
        {
            g.setColour(accent.withAlpha(0.38f));
            g.fillEllipse(ledX - 4.5f, ledY - 4.5f, 9.0f, 9.0f);
            g.setColour(accent);
            g.fillEllipse(ledX - 2.3f, ledY - 2.3f, 4.6f, 4.6f);
        }
        else
        {
            g.setColour(AnatomyColors::textDim.withAlpha(0.55f));
            g.drawEllipse(ledX - 2.3f, ledY - 2.3f, 4.6f, 4.6f, 1.1f);
        }

        const bool wide = (getWidth() >= 64);
        const juce::String label = isStretch ? (wide ? "STRETCH" : "STRC")
                                             : (wide ? "RESAMPLE" : "RSMP");

        g.setColour(isStretch ? accent : AnatomyColors::text.withAlpha(0.88f));
        g.setFont(juce::Font(juce::FontOptions(wide ? 8.8f : 9.0f, juce::Font::bold)));
        const int textX = static_cast<int>(ledX) + 5;
        g.drawText(label, textX, 0, getWidth() - textX - 2, getHeight(),
                   juce::Justification::centred, false);
    }

private:
    std::function<juce::Colour()> getAccent;
};
