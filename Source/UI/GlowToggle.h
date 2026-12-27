// ==========================================
// File: GlowToggle.h
// 精密ハードウェアLED式トグルスイッチ (動的テーマ色連動対応)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ColorPalette.h"
#include <functional>

class GlowToggle : public juce::ToggleButton
{
public:
    enum class IconKind { LedDot, ZeroCross, SoloBadge, BypassAB };

    GlowToggle(const juce::String& text, juce::Colour accentColour, IconKind kind = IconKind::LedDot)
        : juce::ToggleButton(text), accent(accentColour), iconKind(kind) {}

    GlowToggle(const juce::String& text, std::function<juce::Colour()> colourGetter, IconKind kind = IconKind::LedDot)
        : juce::ToggleButton(text), accentGetter(std::move(colourGetter)), iconKind(kind) {}

    void setAccentColour(juce::Colour c) noexcept { accent = c; accentGetter = nullptr; repaint(); }
    void setIconKind(IconKind k) noexcept { iconKind = k; repaint(); }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const bool on = getToggleState();
        const juce::Colour col = accentGetter ? accentGetter() : accent;
        constexpr float rad = 3.5f;

        const bool light = AnatomyColors::isLight;
        juce::Colour topCol = on ? col.withAlpha(highlighted ? (light ? 0.24f : 0.30f) : (light ? 0.16f : 0.22f))
                                 : (light ? AnatomyColors::knobTrack.brighter(down ? 0.12f : (highlighted ? 0.36f : 0.26f))
                                          : AnatomyColors::knobTrack.brighter(down ? 0.20f : (highlighted ? 0.12f : 0.04f)));
        juce::Colour btmCol = on ? col.withAlpha(0.10f)
                                 : (light ? AnatomyColors::knobTrack.brighter(0.08f)
                                          : AnatomyColors::knobTrack.darker(0.18f));

        juce::ColourGradient bgGrad(topCol, r.getX(), r.getY(), btmCol, r.getX(), r.getBottom(), false);
        g.setGradientFill(bgGrad);
        g.fillRoundedRectangle(r, rad);

        g.setColour(AnatomyColors::rimHighlight(on ? 0.14f : (highlighted ? 0.10f : 0.05f), 0.55f));
        g.drawHorizontalLine(static_cast<int>(r.getY()) + 1, r.getX() + rad, r.getRight() - rad);

        // 外枠
        g.setColour(on ? col.withAlpha(0.88f) : (highlighted ? col.withAlpha(0.42f) : AnatomyColors::panelLine));
        g.drawRoundedRectangle(r, rad, on ? 1.15f : 1.0f);

        // 左アイコン / LED インジケーター
        const float cx = r.getX() + 9.0f;
        const float cy = r.getCentreY();
        if (iconKind == IconKind::ZeroCross)
        {
            // ゼロクロス照準記号 (⌖)
            const juce::Colour ic = on ? col : AnatomyColors::textDim.withAlpha(0.60f);
            g.setColour(ic);
            g.drawEllipse(cx - 3.3f, cy - 3.3f, 6.6f, 6.6f, 1.1f);
            g.drawLine(cx - 5.2f, cy, cx + 5.2f, cy, 1.0f);
            g.drawLine(cx, cy - 5.2f, cx, cy + 5.2f, 1.0f);
        }
        else if (iconKind == IconKind::BypassAB)
        {
            // バイパス電源リング
            const juce::Colour ic = on ? col : AnatomyColors::textDim.withAlpha(0.60f);
            g.setColour(ic);
            juce::Path arc;
            arc.addCentredArc(cx, cy, 3.6f, 3.6f, 0.0f, 0.55f, juce::MathConstants<float>::twoPi - 0.55f, true);
            g.strokePath(arc, juce::PathStrokeType(1.2f));
            g.drawLine(cx, cy - 4.4f, cx, cy - 0.5f, 1.2f);
        }
        else
        {
            if (on)
            {
                g.setColour(col.withAlpha(0.36f));
                g.fillEllipse(cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
                g.setColour(col);
                g.fillEllipse(cx - 2.3f, cy - 2.3f, 4.6f, 4.6f);
            }
            else
            {
                g.setColour(AnatomyColors::textDim.withAlpha(0.45f));
                g.drawEllipse(cx - 2.3f, cy - 2.3f, 4.6f, 4.6f, 1.0f);
            }
        }

        // テキスト
        g.setColour(on ? AnatomyColors::text : AnatomyColors::emphasisColour(AnatomyColors::textDim, highlighted ? 0.20f : 0.0f));
        const float fontSize = (getWidth() < 46) ? 8.8f : 9.4f;
        g.setFont(AnatomyColors::monoFont(fontSize, true));
        const int textX = static_cast<int>(cx) + 6;
        g.drawFittedText(getButtonText(),
                         juce::Rectangle<int>(textX, 0, std::max(8, getWidth() - textX - 3), getHeight()),
                         juce::Justification::centredLeft, 1, 0.85f);
    }

private:
    juce::Colour accent { 0xff2ef2d6 };
    std::function<juce::Colour()> accentGetter;
    IconKind iconKind = IconKind::LedDot;
};

/**
 * PitchModeToggle (V1.3.7+)
 * 各レーン (Transient / Tonal / Layer) の RESAMPLE <-> STRETCH (Signalsmith Stretch) 切替ピル。
 */
class PitchModeToggle final : public juce::ToggleButton
{
public:
    explicit PitchModeToggle(std::function<juce::Colour()> accentGetter)
        : getAccent(std::move(accentGetter))
    {
        setTooltip("Pitch Mode: RESAMPLE (0-latency, punchy speed shift) / STRETCH (Signalsmith Stretch, preserves length)");
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const bool isStretch = getToggleState();
        const juce::Colour accent = getAccent ? getAccent() : AnatomyColors::mint;
        constexpr float rad = 3.5f;

        const bool light = AnatomyColors::isLight;
        juce::Colour topCol = isStretch
            ? accent.withAlpha(highlighted ? (light ? 0.24f : 0.30f) : (light ? 0.16f : 0.22f))
            : (light ? AnatomyColors::knobTrack.brighter(down ? 0.12f : (highlighted ? 0.36f : 0.26f))
                     : AnatomyColors::knobTrack.brighter(down ? 0.18f : (highlighted ? 0.12f : 0.04f)));
        juce::Colour btmCol = isStretch
            ? accent.withAlpha(0.10f)
            : (light ? AnatomyColors::knobTrack.brighter(0.08f) : AnatomyColors::knobTrack.darker(0.18f));

        juce::ColourGradient bgGrad(topCol, r.getX(), r.getY(), btmCol, r.getX(), r.getBottom(), false);
        g.setGradientFill(bgGrad);
        g.fillRoundedRectangle(r, rad);

        g.setColour(AnatomyColors::rimHighlight(isStretch ? 0.14f : 0.05f, 0.55f));
        g.drawHorizontalLine(static_cast<int>(r.getY()) + 1, r.getX() + rad, r.getRight() - rad);

        g.setColour(isStretch ? accent.withAlpha(0.90f) : (highlighted ? accent.withAlpha(0.45f) : AnatomyColors::panelLine));
        g.drawRoundedRectangle(r, rad, isStretch ? 1.15f : 1.0f);

        const float ledX = r.getX() + 7.5f;
        const float ledY = r.getCentreY();
        if (isStretch)
        {
            g.setColour(accent.withAlpha(0.38f));
            g.fillEllipse(ledX - 4.5f, ledY - 4.5f, 9.0f, 9.0f);
            g.setColour(accent);
            g.fillEllipse(ledX - 2.2f, ledY - 2.2f, 4.4f, 4.4f);
        }
        else
        {
            g.setColour(AnatomyColors::textDim.withAlpha(0.55f));
            g.drawEllipse(ledX - 2.2f, ledY - 2.2f, 4.4f, 4.4f, 1.0f);
        }

        const bool wide = (getWidth() >= 64);
        const juce::String label = isStretch ? (wide ? "STRETCH" : "STRC")
                                             : (wide ? "RESAMPLE" : "RSMP");

        g.setColour(isStretch ? AnatomyColors::emphasisColour(accent, 0.15f) : AnatomyColors::text.withAlpha(0.90f));
        g.setFont(AnatomyColors::monoFont(wide ? 8.6f : 8.8f, true));
        const int textX = static_cast<int>(ledX) + 5;
        g.drawFittedText(label,
                         juce::Rectangle<int>(textX, 0, std::max(8, getWidth() - textX - 2), getHeight()),
                         juce::Justification::centred, 1, 0.85f);
    }

private:
    std::function<juce::Colour()> getAccent;
};

/**
 * CompactPillToggle (V1.3.14+)
 * レーンヘッダー用シングルレター L / M / S ハードウェアキースイッチ (20x21px 推奨)。
 * ON 時はアクセント色でソリッド点灯＋contrastTextFor() で全12テーマ高コントラストを確保。
 */
class CompactPillToggle final : public juce::ToggleButton
{
public:
    CompactPillToggle(const juce::String& letter,
                      std::function<juce::Colour()> colourGetter,
                      const juce::String& tip = {})
        : juce::ToggleButton(letter), accentGetter(std::move(colourGetter))
    {
        if (tip.isNotEmpty())
            setTooltip(tip);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const bool on = getToggleState();
        const juce::Colour col = accentGetter ? accentGetter() : AnatomyColors::accentTransient;
        constexpr float rad = 3.0f;

        if (on)
        {
            const juce::Colour fillCol = highlighted ? col.brighter(0.10f) : col;
            g.setColour(fillCol);
            g.fillRoundedRectangle(r, rad);
            g.setColour(fillCol.brighter(0.22f));
            g.drawRoundedRectangle(r, rad, 1.0f);
            g.setColour(AnatomyColors::contrastTextFor(fillCol));
        }
        else
        {
            const bool light = AnatomyColors::isLight;
            const juce::Colour bg = light
                ? AnatomyColors::knobTrack.brighter(down ? 0.12f : (highlighted ? 0.36f : 0.24f))
                : AnatomyColors::knobTrack.brighter(down ? 0.18f : (highlighted ? 0.12f : 0.03f));
            g.setColour(bg);
            g.fillRoundedRectangle(r, rad);
            g.setColour(highlighted ? col.withAlpha(0.60f) : AnatomyColors::panelLine);
            g.drawRoundedRectangle(r, rad, 0.9f);
            g.setColour(highlighted ? AnatomyColors::emphasisColour(col, 0.15f)
                                    : AnatomyColors::textDim.withAlpha(0.92f));
        }

        g.setFont(AnatomyColors::monoFont(9.2f, true));
        g.drawText(getButtonText(), getLocalBounds(), juce::Justification::centred, false);
    }

private:
    std::function<juce::Colour()> accentGetter;
};

/**
 * LaneSubTabBar (Phase 2 / V1.3.16+)
 * 各ソースレーン共通の [MAIN | MIX] サブタブ切替バー。
 * 非アクティブ側タブのパラメータが既定値から変更されている場合、小さなアクセントドット LED を表示。
 */
class LaneSubTabBar final : public juce::Component
{
public:
    LaneSubTabBar(std::function<juce::Colour()> colourGetter, bool verticalLayout = true,
                  const juce::String& firstLabel = "MAIN", const juce::String& secondLabel = "MIX")
        : accentGetter(std::move(colourGetter)), vertical(verticalLayout),
          label0(firstLabel), label1(secondLabel)
    {
    }

    void setActiveTab(int tab) // 0=MAIN, 1=MIX
    {
        const int clamped = juce::jlimit(0, 1, tab);
        if (activeTab != clamped)
        {
            activeTab = clamped;
            repaint();
            if (onTabChanged) onTabChanged(activeTab);
        }
    }

    int getActiveTab() const noexcept { return activeTab; }

    void setTabDirtyFlags(bool mainDirty, bool mixDirty) noexcept
    {
        if (dirty[0] != mainDirty || dirty[1] != mixDirty)
        {
            dirty[0] = mainDirty;
            dirty[1] = mixDirty;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const juce::Colour accent = accentGetter ? accentGetter() : AnatomyColors::accentTransient;
        const bool light = AnatomyColors::isLight;

        auto drawOne = [&](juce::Rectangle<float> r, const juce::String& label, int idx) {
            const bool isOn = (activeTab == idx);
            if (isOn)
            {
                g.setColour(accent.withAlpha(light ? 0.22f : 0.28f));
                g.fillRoundedRectangle(r, 3.0f);
                g.setColour(accent.withAlpha(0.90f));
                g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 1.0f);
                g.setColour(AnatomyColors::emphasisColour(accent, 0.16f));
            }
            else
            {
                g.setColour(AnatomyColors::knobTrack.withAlpha(light ? 0.45f : 0.50f));
                g.fillRoundedRectangle(r, 3.0f);
                g.setColour(AnatomyColors::panelLine);
                g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 0.85f);
                g.setColour(AnatomyColors::textDim.withAlpha(0.90f));
            }

            g.setFont(AnatomyColors::monoFont(vertical ? 8.2f : 7.8f, true));
            g.drawText(label, r.toNearestInt(), juce::Justification::centred, false);

            // 非アクティブ側で変更がある場合にアクセントドット LED を点灯
            if (!isOn && dirty[idx])
            {
                const float dx = r.getRight() - 5.5f;
                const float dy = r.getY() + 3.0f;
                g.setColour(accent.withAlpha(0.40f));
                g.fillEllipse(dx - 2.2f, dy - 2.2f, 6.4f, 6.4f);
                g.setColour(accent);
                g.fillEllipse(dx - 0.8f, dy - 0.8f, 3.6f, 3.6f);
            }
        };

        const auto b = getLocalBounds().toFloat();
        if (vertical)
        {
            const float halfH = (b.getHeight() - 3.0f) * 0.5f;
            drawOne(b.withHeight(halfH), label0, 0);
            drawOne(b.withY(b.getY() + halfH + 3.0f).withHeight(halfH), label1, 1);
        }
        else
        {
            const float halfW = (b.getWidth() - 2.0f) * 0.5f;
            drawOne(b.withWidth(halfW), label0, 0);
            drawOne(b.withX(b.getX() + halfW + 2.0f).withWidth(halfW), label1, 1);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (vertical)
            setActiveTab(e.y < getHeight() / 2 ? 0 : 1);
        else
            setActiveTab(e.x < getWidth() / 2 ? 0 : 1);
    }

    std::function<void(int)> onTabChanged;

private:
    std::function<juce::Colour()> accentGetter;
    bool vertical = true;
    juce::String label0 { "MAIN" };
    juce::String label1 { "MIX" };
    int activeTab = 0;
    bool dirty[2] = { false, false };
};

/**
 * CompactModeButton (Phase 2 / V1.3.16+)
 * REV / Ø などのコンパクトなキーキャップトグルボタン。
 */
class CompactModeButton final : public juce::ToggleButton
{
public:
    CompactModeButton(const juce::String& label,
                      std::function<juce::Colour()> colourGetter,
                      const juce::String& tip = {})
        : juce::ToggleButton(label), accentGetter(std::move(colourGetter))
    {
        if (tip.isNotEmpty())
            setTooltip(tip);
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const bool on = getToggleState();
        const juce::Colour col = accentGetter ? accentGetter() : AnatomyColors::accentTransient;
        constexpr float rad = 3.0f;

        if (on)
        {
            const juce::Colour fillCol = highlighted ? col.brighter(0.08f) : col;
            g.setColour(fillCol);
            g.fillRoundedRectangle(r, rad);
            g.setColour(fillCol.brighter(0.20f));
            g.drawRoundedRectangle(r, rad, 1.0f);
            g.setColour(AnatomyColors::contrastTextFor(fillCol));
        }
        else
        {
            const bool light = AnatomyColors::isLight;
            const juce::Colour bg = light
                ? AnatomyColors::knobTrack.brighter(down ? 0.12f : (highlighted ? 0.36f : 0.24f))
                : AnatomyColors::knobTrack.brighter(down ? 0.18f : (highlighted ? 0.12f : 0.03f));
            g.setColour(bg);
            g.fillRoundedRectangle(r, rad);
            g.setColour(highlighted ? col.withAlpha(0.58f) : AnatomyColors::panelLine);
            g.drawRoundedRectangle(r, rad, 0.9f);
            g.setColour(highlighted ? AnatomyColors::emphasisColour(col, 0.15f)
                                    : AnatomyColors::text.withAlpha(0.84f));
        }

        const float fs = (getWidth() < 26) ? 9.5f : 8.2f;
        g.setFont(AnatomyColors::monoFont(fs, true));
        g.drawText(getButtonText(), getLocalBounds(), juce::Justification::centred, false);
    }

private:
    std::function<juce::Colour()> accentGetter;
};

/**
 * OneShotActionButton
 * ON/OFF 状態を持たないワンショット実行用ボタン (AUTO / MATCH 等)。
 * Idle 時はニュートラル外観でトグルスイッチとの誤認を防ぎ、
 * 実行直後のみ一時的に結果テキストとアクセント/エラー色でフラッシュ表示する。
 */
class OneShotActionButton final : public juce::TextButton,
                                  private juce::Timer
{
public:
    enum class FeedbackKind { None, Success, Fail };

    OneShotActionButton(const juce::String& idleText,
                        std::function<juce::Colour()> colourGetter)
        : juce::TextButton(idleText), baseLabel(idleText), accentGetter(std::move(colourGetter))
    {
        setClickingTogglesState(false);
    }

    ~OneShotActionButton() override
    {
        stopTimer();
    }

    void triggerFeedback(const juce::String& tempText, FeedbackKind kind, int durationMs = 1800)
    {
        feedbackKind = kind;
        feedbackText = tempText;
        stopTimer();
        startTimer(std::max(300, durationMs));
        repaint();
    }

    void clearFeedback()
    {
        stopTimer();
        feedbackKind = FeedbackKind::None;
        feedbackText.clear();
        repaint();
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const bool enabled = isEnabled();
        const bool light = AnatomyColors::isLight;
        const juce::Colour accent = accentGetter ? accentGetter() : AnatomyColors::accentTransient;
        constexpr float rad = 3.0f;

        juce::Colour bg, border, fg;
        juce::String label = baseLabel;

        if (!enabled)
        {
            bg = AnatomyColors::knobTrack.withAlpha(light ? 0.28f : 0.30f);
            border = AnatomyColors::panelLine.withAlpha(0.55f);
            fg = AnatomyColors::textDim.withAlpha(0.45f);
        }
        else if (feedbackKind == FeedbackKind::Success)
        {
            bg = accent;
            border = accent.brighter(0.18f);
            fg = AnatomyColors::contrastTextFor(accent);
            label = feedbackText;
        }
        else if (feedbackKind == FeedbackKind::Fail)
        {
            const juce::Colour err = AnatomyColors::rose;
            bg = err.withAlpha(light ? 0.22f : 0.28f);
            border = err.withAlpha(0.85f);
            fg = AnatomyColors::emphasisColour(err, 0.16f);
            label = feedbackText;
        }
        else
        {
            bg = light
                ? AnatomyColors::knobTrack.brighter(down ? 0.08f : (highlighted ? 0.42f : 0.32f))
                : AnatomyColors::knobTrack.brighter(down ? 0.22f : (highlighted ? 0.16f : 0.06f));
            border = highlighted ? accent.withAlpha(0.75f) : AnatomyColors::panelLine.brighter(light ? -0.08f : 0.10f);
            fg = highlighted ? AnatomyColors::emphasisColour(accent, 0.16f) : AnatomyColors::text.withAlpha(0.88f);
        }

        g.setColour(bg);
        g.fillRoundedRectangle(r, rad);
        g.setColour(border);
        g.drawRoundedRectangle(r, rad, (feedbackKind != FeedbackKind::None && enabled) ? 1.05f : 0.9f);

        const float fs = (getHeight() <= 14) ? 7.4f : 8.0f;
        g.setFont(AnatomyColors::monoFont(fs, true));
        g.setColour(fg);
        g.drawFittedText(label, getLocalBounds().reduced(2, 0), juce::Justification::centred, 1, 0.78f);
    }

private:
    void timerCallback() override
    {
        clearFeedback();
    }

    juce::String baseLabel;
    juce::String feedbackText;
    FeedbackKind feedbackKind = FeedbackKind::None;
    std::function<juce::Colour()> accentGetter;
};

namespace AnatomyMixUi
{
    inline void applyMixKnobFormatters(juce::Slider& pan, juce::Slider& width,
                                       juce::Slider& hpf, juce::Slider& lpf)
    {
        pan.textFromValueFunction = [](double v) -> juce::String {
            const int pct = juce::roundToInt(v * 100.0);
            if (pct == 0) return "C";
            return (pct < 0 ? "L" : "R") + juce::String(std::abs(pct));
        };
        width.textFromValueFunction = [](double v) -> juce::String {
            return juce::String(juce::roundToInt(v * 100.0)) + "%";
        };
        hpf.textFromValueFunction = [](double v) -> juce::String {
            if (v <= 21.0) return "OFF";
            if (v >= 1000.0) return juce::String(v * 0.001, 1) + "k";
            return juce::String(juce::roundToInt(v)) + "Hz";
        };
        lpf.textFromValueFunction = [](double v) -> juce::String {
            if (v >= 19900.0) return "OFF";
            if (v >= 1000.0) return juce::String(v * 0.001, 1) + "k";
            return juce::String(juce::roundToInt(v)) + "Hz";
        };
        pan.updateText();
        width.updateText();
        hpf.updateText();
        lpf.updateText();
    }
}
