// ==========================================
// File: ArcDial.cpp
// ANATOMY Precision Acoustic Lab 統一 LookAndFeel 実装
// ==========================================
#include "ArcDial.h"
#include "ColorPalette.h"
#include <cmath>

ArcDialLookAndFeel::ArcDialLookAndFeel()
{
    syncThemeColours();
}

void ArcDialLookAndFeel::syncThemeColours()
{
    setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

    setColour(juce::ComboBox::backgroundColourId, AnatomyColors::knobTrack);
    setColour(juce::ComboBox::textColourId, AnatomyColors::text);
    setColour(juce::ComboBox::outlineColourId, AnatomyColors::panelLine);
    setColour(juce::ComboBox::arrowColourId, AnatomyColors::textDim);

    setColour(juce::PopupMenu::backgroundColourId, AnatomyColors::panel);
    setColour(juce::PopupMenu::textColourId, AnatomyColors::text);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, AnatomyColors::accentFull.withAlpha(0.24f));
    setColour(juce::PopupMenu::highlightedTextColourId, AnatomyColors::text);

    setColour(juce::ToggleButton::textColourId, AnatomyColors::text);
    setColour(juce::ToggleButton::tickColourId, AnatomyColors::mint);
    setColour(juce::ToggleButton::tickDisabledColourId, AnatomyColors::textDim);

    setColour(juce::Label::textColourId, AnatomyColors::textDim);
    setColour(juce::TooltipWindow::backgroundColourId, AnatomyColors::panel);
    setColour(juce::TooltipWindow::textColourId, AnatomyColors::text);
    setColour(juce::TooltipWindow::outlineColourId, AnatomyColors::accentTransient.withAlpha(0.55f));

    setColour(juce::BubbleComponent::backgroundColourId, AnatomyColors::scopeBg.withAlpha(0.95f));
    setColour(juce::BubbleComponent::outlineColourId, AnatomyColors::accentFull.withAlpha(0.55f));
}

void ArcDialLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                          float sliderPos, float rotaryStartAngle,
                                          float rotaryEndAngle, juce::Slider& slider)
{
    const float size = static_cast<float>(juce::jmin(width, height));
    const float cx = static_cast<float>(x) + static_cast<float>(width) * 0.5f;
    const float cy = static_cast<float>(y) + static_cast<float>(height) * 0.5f;

    const bool enabled = slider.isEnabled();
    const bool hovered = enabled && slider.isMouseOverOrDragging();
    const bool dragging = enabled && slider.isMouseButtonDown();

    const float outerRadius = std::max(8.0f, size * 0.5f - 2.5f);
    const float tickOuterR  = outerRadius;
    const float tickInnerR  = outerRadius - (size >= 44.0f ? 2.6f : 1.8f);
    const float arcRadius   = tickInnerR - 2.8f;
    const float capRadius   = std::max(5.0f, arcRadius - (size >= 44.0f ? 4.4f : 3.6f));
    const float arcThick    = (size >= 48.0f) ? 3.2f : 2.6f;

    const float angleSpan = rotaryEndAngle - rotaryStartAngle;
    const float valAngle  = rotaryStartAngle + sliderPos * angleSpan;

    auto baseColour = slider.findColour(juce::Slider::rotarySliderFillColourId);
    if (!enabled) baseColour = AnatomyColors::textDim.withAlpha(0.4f);
    else if (dragging) baseColour = AnatomyColors::emphasisColour(baseColour, 0.24f);
    else if (hovered)  baseColour = AnatomyColors::emphasisColour(baseColour, 0.12f);

    // バイポーラ判定 (0 が最小〜最大の内部にあるパラメータは 12 時基準のセンターゼロ表示)
    const double minV = slider.getMinimum();
    const double maxV = slider.getMaximum();
    const bool isBipolar = (minV < -1.0e-5 && maxV > 1.0e-5)
                        || static_cast<bool>(slider.getProperties().getWithDefault("bipolar", false));
    float zeroNorm = 0.0f;
    if (isBipolar)
        zeroNorm = static_cast<float>(juce::jlimit(0.0, 1.0, slider.valueToProportionOfLength(0.0)));
    const float startArcAngle = isBipolar ? (rotaryStartAngle + zeroNorm * angleSpan) : rotaryStartAngle;

    // 1. 外周精密ティック目盛り (15本: 端点・中央はやや強調)
    const int numTicks = (size >= 42.0f) ? 15 : 11;
    for (int i = 0; i < numTicks; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(numTicks - 1);
        const float a = rotaryStartAngle + t * angleSpan;
        const bool isMajor = (i == 0 || i == numTicks - 1 || i == numTicks / 2);

        bool lit = false;
        if (enabled)
        {
            if (isBipolar)
                lit = (sliderPos >= zeroNorm) ? (t >= zeroNorm - 0.01f && t <= sliderPos + 0.01f)
                                              : (t <= zeroNorm + 0.01f && t >= sliderPos - 0.01f);
            else
                lit = (t <= sliderPos + 0.01f);
        }

        const float r0 = isMajor ? (tickInnerR - 0.8f) : tickInnerR;
        const float r1 = tickOuterR;
        const float sinA = std::sin(a);
        const float cosA = -std::cos(a);

        g.setColour(lit ? baseColour.withAlpha(dragging ? 0.90f : 0.65f)
                        : AnatomyColors::textDim.withAlpha(isMajor ? 0.42f : 0.22f));
        g.drawLine(cx + sinA * r0, cy + cosA * r0,
                   cx + sinA * r1, cy + cosA * r1,
                   isMajor ? 1.25f : 0.9f);
    }

    // 2. 背景溝トラック (開始〜終了角の正確な円弧)
    {
        juce::Path trackPath;
        trackPath.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
        if (AnatomyColors::isLight)
        {
            g.setColour(AnatomyColors::knobTrack.darker(0.20f));
            g.strokePath(trackPath, juce::PathStrokeType(arcThick + 1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(AnatomyColors::knobTrack.brighter(0.08f));
            g.strokePath(trackPath, juce::PathStrokeType(arcThick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
        {
            g.setColour(AnatomyColors::scopeBg.withAlpha(0.9f));
            g.strokePath(trackPath, juce::PathStrokeType(arcThick + 1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(AnatomyColors::knobTrack.brighter(0.08f));
            g.strokePath(trackPath, juce::PathStrokeType(arcThick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // 3. アクティブ値アーク + ソフトレーザーグロー
    if (std::abs(valAngle - startArcAngle) > 0.008f)
    {
        const float a0 = std::min(startArcAngle, valAngle);
        const float a1 = std::max(startArcAngle, valAngle);

        juce::Path valPath;
        valPath.addCentredArc(cx, cy, arcRadius, arcRadius, 0.0f, a0, a1, true);

        // 外側ソフトグロー
        g.setColour(baseColour.withAlpha(AnatomyColors::isLight ? (dragging ? 0.22f : 0.12f)
                                                                : (dragging ? 0.30f : (hovered ? 0.22f : 0.14f))));
        g.strokePath(valPath, juce::PathStrokeType(arcThick + 3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // 精密コアアーク
        juce::ColourGradient grad(baseColour.darker(0.16f), cx - arcRadius, cy + arcRadius * 0.4f,
                                  AnatomyColors::emphasisColour(baseColour, 0.24f), cx + arcRadius, cy - arcRadius * 0.4f, false);
        g.setGradientFill(grad);
        g.strokePath(valPath, juce::PathStrokeType(arcThick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // 4. 中央アルミエンコーダーキャップ
    {
        const juce::Rectangle<float> capRect(cx - capRadius, cy - capRadius, capRadius * 2.0f, capRadius * 2.0f);
        const bool light = AnatomyColors::isLight;

        // 落下シャドウ
        g.setColour(juce::Colours::black.withAlpha(light ? 0.20f : 0.50f));
        g.fillEllipse(capRect.translated(0.0f, 1.2f).expanded(0.6f));

        // 金属キャップ本体グラデ
        juce::ColourGradient capGrad(
            light ? juce::Colour(hovered ? 0xfff8f9fb : 0xfff1f2f5)
                  : AnatomyColors::panelElevated.brighter(hovered ? 0.16f : 0.08f),
            cx, cy - capRadius,
            light ? AnatomyColors::knobTrack.brighter(0.28f)
                  : AnatomyColors::bg.darker(0.15f),
            cx, cy + capRadius, false);
        g.setGradientFill(capGrad);
        g.fillEllipse(capRect);

        // 微細ベベル外周リング
        g.setColour(hovered ? baseColour.withAlpha(light ? 0.78f : 0.55f)
                            : (light ? AnatomyColors::text.withAlpha(0.28f) : juce::Colours::white.withAlpha(0.10f)));
        g.drawEllipse(capRect.reduced(0.4f), 0.9f);

        // 内側切削ステップリング
        if (capRadius >= 11.0f)
        {
            g.setColour(juce::Colours::black.withAlpha(light ? 0.12f : 0.32f));
            g.drawEllipse(capRect.reduced(2.4f), 0.8f);
        }
    }

    // 5. 精密ポインターライン + 先端発光ドット
    {
        const float sinA = std::sin(valAngle);
        const float cosA = -std::cos(valAngle);
        const float innerP = capRadius * 0.28f;
        const float outerP = capRadius - 2.0f;

        g.setColour(enabled ? AnatomyColors::text : AnatomyColors::textDim);
        g.drawLine(cx + sinA * innerP, cy + cosA * innerP,
                   cx + sinA * outerP, cy + cosA * outerP,
                   dragging ? 2.1f : 1.7f);

        // ポインター先端のアクセントドット
        if (enabled)
        {
            const float dotX = cx + sinA * (outerP - 0.4f);
            const float dotY = cy + cosA * (outerP - 0.4f);
            g.setColour(baseColour);
            g.fillEllipse(dotX - 1.5f, dotY - 1.5f, 3.0f, 3.0f);
        }
    }
}

void ArcDialLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                              const juce::Colour& backgroundColour,
                                              bool highlighted, bool down)
{
    const auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool toggled = button.getToggleState();
    const bool enabled = button.isEnabled();
    const float radius = 4.0f;

    const bool light = AnatomyColors::isLight;
    juce::Colour base = backgroundColour;
    if (!enabled)
        base = AnatomyColors::knobTrack.withAlpha(0.45f);
    else if (down)
        base = light ? base.darker(0.10f) : base.brighter(0.18f);
    else if (highlighted)
        base = light ? base.brighter(0.14f) : base.brighter(0.10f);

    if (toggled && enabled)
    {
        juce::ColourGradient grad(base.brighter(light ? 0.10f : 0.14f), bounds.getX(), bounds.getY(),
                                  base.darker(light ? 0.08f : 0.12f), bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(bounds, radius);

        g.setColour(AnatomyColors::rimHighlight(0.22f, 0.45f));
        g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1,
                             bounds.getX() + radius, bounds.getRight() - radius);

        g.setColour((light ? base.darker(0.25f) : base.brighter(0.35f)).withAlpha(0.88f));
        g.drawRoundedRectangle(bounds, radius, 1.0f);
    }
    else
    {
        juce::Colour topC = light ? base.brighter(0.32f) : base.brighter(0.06f);
        juce::Colour btmC = light ? base.brighter(0.06f) : base.darker(0.16f);
        juce::ColourGradient grad(topC, bounds.getX(), bounds.getY(),
                                  btmC, bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(bounds, radius);

        g.setColour(AnatomyColors::rimHighlight(highlighted ? 0.12f : 0.055f, highlighted ? 0.72f : 0.50f));
        g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1,
                             bounds.getX() + radius, bounds.getRight() - radius);

        juce::Colour textCol = button.findColour(juce::TextButton::textColourOffId);
        juce::Colour border = highlighted ? textCol.withAlpha(0.65f) : AnatomyColors::panelLine;
        g.setColour(border);
        g.drawRoundedRectangle(bounds, radius, 1.0f);
    }
}

void ArcDialLookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button,
                                        bool highlighted, bool /*down*/)
{
    const bool toggled = button.getToggleState();
    const bool enabled = button.isEnabled();
    juce::Colour col = button.findColour(toggled ? juce::TextButton::textColourOnId
                                                 : juce::TextButton::textColourOffId);
    if (!enabled)
        col = col.withAlpha(0.40f);
    else if (highlighted && !toggled)
        col = AnatomyColors::emphasisColour(col, 0.18f);

    const float h = static_cast<float>(button.getHeight());
    const float fontSize = juce::jlimit(8.5f, 11.2f, h * 0.48f);
    g.setFont(AnatomyColors::uiFont(fontSize, true));
    g.setColour(col);

    auto area = button.getLocalBounds().reduced(3, 0);
    g.drawFittedText(button.getButtonText(), area, juce::Justification::centred, 1, 0.85f);
}

void ArcDialLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                                      int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                                      juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)).reduced(0.5f);
    const bool hovered = box.isMouseOver() || isButtonDown;
    const float radius = 4.0f;

    juce::Colour bg = box.findColour(juce::ComboBox::backgroundColourId);
    if (bg.isTransparent()) bg = AnatomyColors::knobTrack;
    juce::Colour outline = box.findColour(juce::ComboBox::outlineColourId);

    const bool light = AnatomyColors::isLight;
    juce::ColourGradient grad(light ? bg.brighter(0.26f) : bg.darker(0.10f), 0.0f, 0.0f,
                              light ? bg.brighter(0.08f) : bg.brighter(0.05f), 0.0f, static_cast<float>(height), false);
    g.setGradientFill(grad);
    g.fillRoundedRectangle(bounds, radius);

    g.setColour(hovered ? AnatomyColors::emphasisColour(outline, 0.30f).withAlpha(0.88f) : outline);
    g.drawRoundedRectangle(bounds, radius, 1.0f);

    // 右端カスタムシェブロン矢印
    const float arrowCx = static_cast<float>(width) - 10.5f;
    const float arrowCy = static_cast<float>(height) * 0.5f;
    juce::Path chevron;
    chevron.startNewSubPath(arrowCx - 3.2f, arrowCy - 1.5f);
    chevron.lineTo(arrowCx, arrowCy + 2.0f);
    chevron.lineTo(arrowCx + 3.2f, arrowCy - 1.5f);
    g.setColour(hovered ? AnatomyColors::text : AnatomyColors::textDim);
    g.strokePath(chevron, juce::PathStrokeType(1.4f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}

void ArcDialLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    label.setBounds(6, 1, box.getWidth() - 22, box.getHeight() - 2);
    label.setFont(AnatomyColors::uiFont(10.5f, true));
}

void ArcDialLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    const auto r = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    g.setColour(AnatomyColors::isLight ? AnatomyColors::scopeBg : AnatomyColors::panel.darker(0.18f));
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(AnatomyColors::isLight ? AnatomyColors::text.withAlpha(0.32f) : AnatomyColors::panelLine.brighter(0.25f));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);
}

void ArcDialLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                           bool isSeparator, bool isActive, bool isHighlighted,
                                           bool isTicked, bool hasSubMenu,
                                           const juce::String& text, const juce::String& shortcutKeyText,
                                           const juce::Drawable* icon, const juce::Colour* textColour)
{
    if (isSeparator)
    {
        auto r = area.reduced(8, 0);
        g.setColour(AnatomyColors::panelLine);
        g.fillRect(r.getX(), r.getCentreY(), r.getWidth(), 1);
        return;
    }

    auto r = area.reduced(3, 1);
    if (isHighlighted && isActive)
    {
        g.setColour(AnatomyColors::accentFull.withAlpha(0.22f));
        g.fillRoundedRectangle(r.toFloat(), 3.0f);
        g.setColour(AnatomyColors::accentTransient);
        g.fillRect(r.getX(), r.getY() + 2, 2, r.getHeight() - 4);
    }

    juce::Colour col = (textColour != nullptr) ? *textColour : AnatomyColors::text;
    if (!isActive) col = AnatomyColors::textDim.withAlpha(0.5f);
    else if (isHighlighted) col = AnatomyColors::emphasisColour(AnatomyColors::text, 0.15f);

    if (isTicked)
    {
        g.setColour(AnatomyColors::accentTransient);
        g.fillEllipse(static_cast<float>(r.getX() + 6), static_cast<float>(r.getCentreY()) - 2.5f, 5.0f, 5.0f);
    }
    else if (icon != nullptr)
    {
        icon->drawWithin(g, r.removeFromLeft(20).toFloat().reduced(2.0f), juce::RectanglePlacement::centred, 1.0f);
    }

    g.setColour(col);
    g.setFont(AnatomyColors::uiFont(11.0f, isTicked || isHighlighted));
    auto textArea = r.withTrimmedLeft(18).withTrimmedRight(hasSubMenu ? 16 : 6);
    g.drawFittedText(text, textArea, juce::Justification::centredLeft, 1);

    if (shortcutKeyText.isNotEmpty())
    {
        g.setFont(AnatomyColors::monoFont(9.5f));
        g.setColour(AnatomyColors::textDim);
        g.drawText(shortcutKeyText, textArea, juce::Justification::centredRight, false);
    }

    if (hasSubMenu)
    {
        const float cx = static_cast<float>(r.getRight() - 8);
        const float cy = static_cast<float>(r.getCentreY());
        juce::Path tri;
        tri.addTriangle(cx - 2.5f, cy - 3.5f, cx - 2.5f, cy + 3.5f, cx + 2.5f, cy);
        g.setColour(AnatomyColors::textDim);
        g.fillPath(tri);
    }
}

void ArcDialLookAndFeel::drawPopupMenuSectionHeader(juce::Graphics& g, const juce::Rectangle<int>& area,
                                                    const juce::String& sectionName)
{
    g.setFont(AnatomyColors::monoFont(9.5f, true));
    g.setColour(AnatomyColors::accentTransient.withAlpha(0.85f));
    g.drawText(sectionName, area.reduced(10, 0), juce::Justification::centredLeft, true);
}

void ArcDialLookAndFeel::drawTooltip(juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    g.setColour(AnatomyColors::scopeBg.withAlpha(0.96f));
    g.fillRoundedRectangle(r, 4.0f);

    g.setColour(AnatomyColors::accentTransient);
    g.fillRect(1.0f, 3.0f, 2.0f, static_cast<float>(height) - 6.0f);

    g.setColour(AnatomyColors::isLight ? AnatomyColors::text.withAlpha(0.30f) : AnatomyColors::panelLine.brighter(0.25f));
    g.drawRoundedRectangle(r.reduced(0.5f), 4.0f, 1.0f);

    g.setColour(AnatomyColors::text);
    g.setFont(AnatomyColors::uiFont(11.0f, false));
    g.drawFittedText(text, juce::Rectangle<int>(8, 3, width - 12, height - 6),
                     juce::Justification::centredLeft, 3);
}

juce::Label* ArcDialLookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    auto* l = juce::LookAndFeel_V4::createSliderTextBox(slider);
    l->setFont(AnatomyColors::monoFont(9.8f, false));
    l->setColour(juce::Label::textColourId, AnatomyColors::text.withAlpha(0.92f));
    l->setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour(juce::Label::outlineColourId, juce::Colours::transparentBlack);
    return l;
}
