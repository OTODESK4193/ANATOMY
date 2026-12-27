// ==========================================
// File: DragExportButton.h
// DAW/デスクトップへ安全にD&D可能なエクスポートボタン (ベクターアイコン + callAsync OLE安全版)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ColorPalette.h"
#include <functional>

class DragExportButton final : public juce::TextButton
{
public:
    DragExportButton(const juce::String& text = "EXP", juce::Colour accent = juce::Colours::white)
        : juce::TextButton(text), accentColour(accent)
    {
        setTooltip("Drag & Drop rendered WAV directly to DAW track or folder");
    }

    DragExportButton(const juce::String& text, std::function<juce::Colour()> colourGetter)
        : juce::TextButton(text), accentGetter(std::move(colourGetter))
    {
        setTooltip("Drag & Drop rendered WAV directly to DAW track or folder");
    }

    void setFileGenerator(std::function<juce::File()> generator)
    {
        getFile = std::move(generator);
    }

    void setAccentColour(juce::Colour c)
    {
        accentColour = c;
        accentGetter = nullptr;
        repaint();
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        const juce::Colour col = accentGetter ? accentGetter() : accentColour;
        const bool active = dragStarted || down;
        constexpr float rad = 3.5f;

        const bool light = AnatomyColors::isLight;
        juce::Colour topCol = active ? col.withAlpha(light ? 0.24f : 0.32f)
                                     : (light ? AnatomyColors::knobTrack.brighter(highlighted ? 0.36f : 0.26f)
                                              : AnatomyColors::knobTrack.brighter(highlighted ? 0.14f : 0.05f));
        juce::Colour btmCol = active ? col.withAlpha(0.14f)
                                     : (light ? AnatomyColors::knobTrack.brighter(0.08f)
                                              : AnatomyColors::knobTrack.darker(0.18f));

        juce::ColourGradient grad(topCol, r.getX(), r.getY(), btmCol, r.getX(), r.getBottom(), false);
        g.setGradientFill(grad);
        g.fillRoundedRectangle(r, rad);

        g.setColour(AnatomyColors::rimHighlight(highlighted || active ? 0.14f : 0.055f, 0.55f));
        g.drawHorizontalLine(static_cast<int>(r.getY()) + 1, r.getX() + rad, r.getRight() - rad);

        g.setColour(active ? col : (highlighted ? col.withAlpha(0.75f) : col.withAlpha(light ? 0.55f : 0.35f)));
        g.drawRoundedRectangle(r, rad, 1.0f);

        // 左端ベクター書き出しアイコン (↓ + トレイ)
        const float ix = r.getX() + 7.5f;
        const float iy = r.getCentreY();
        const juce::Colour fg = highlighted || active ? AnatomyColors::emphasisColour(col, 0.18f) : col;
        g.setColour(fg);
        g.drawLine(ix, iy - 4.0f, ix, iy + 1.8f, 1.25f);
        g.drawLine(ix - 2.6f, iy - 0.8f, ix, iy + 2.0f, 1.25f);
        g.drawLine(ix + 2.6f, iy - 0.8f, ix, iy + 2.0f, 1.25f);
        g.drawLine(ix - 3.6f, iy + 3.8f, ix + 3.6f, iy + 3.8f, 1.25f);

        // ラベル
        const int textX = static_cast<int>(ix) + 6;
        g.setFont(AnatomyColors::monoFont(getWidth() >= 54 ? 9.2f : 8.8f, true));
        g.drawFittedText(getButtonText(),
                         juce::Rectangle<int>(textX, 0, std::max(10, getWidth() - textX - 2), getHeight()),
                         juce::Justification::centredLeft, 1, 0.85f);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseDown(e);
        dragStarted = false;
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseDrag(e);

        if (!dragStarted && e.getDistanceFromDragStart() > 4)
        {
            dragStarted = true;
            repaint();
            if (getFile)
            {
                juce::File wav = getFile();
                if (wav.existsAsFile())
                {
                    juce::StringArray files;
                    files.add(wav.getFullPathName());

                    // mouseDrag のイベントディスパッチから完全に脱出してトップレベルメッセージループから OLE DoDragDrop を呼ぶ
                    juce::Component::SafePointer<DragExportButton> safeThis(this);
                    juce::MessageManager::callAsync([safeThis, files]()
                    {
                        if (safeThis == nullptr) return;

                        juce::DragAndDropContainer::performExternalDragDropOfFiles(
                            files, false, nullptr,
                            [safeThis]()
                            {
                                if (safeThis != nullptr)
                                {
                                    safeThis->dragStarted = false;
                                    safeThis->repaint();
                                }
                            });
                    });
                }
                else
                {
                    dragStarted = false;
                    repaint();
                }
            }
        }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        juce::TextButton::mouseUp(e);
        dragStarted = false;
        repaint();
    }

private:
    std::function<juce::File()> getFile;
    juce::Colour accentColour;
    std::function<juce::Colour()> accentGetter;
    bool dragStarted = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DragExportButton)
};
