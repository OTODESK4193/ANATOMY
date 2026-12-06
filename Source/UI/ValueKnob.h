// ==========================================
// File: ValueKnob.h
// 精密エンコーダー操作対応ロータリースライダー
// - 右クリック: 数値直接入力
// - ダブルクリック: パラメータ既定値へ復帰
// - ホバー発光フィードバック & Shift/Ctrl 微調整
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "ColorPalette.h"

class ValueKnob : public juce::Slider
{
public:
    ValueKnob()
    {
        setMouseDragSensitivity(175);
        setVelocityBasedMode(false);
    }

    /** APVTS パラメータのデフォルト値をダブルクリック復帰値として自動登録 */
    void bindDefaultFromParameter(const juce::RangedAudioParameter* param)
    {
        if (param != nullptr)
        {
            const double defVal = static_cast<double>(param->convertFrom0to1(param->getDefaultValue()));
            setDoubleClickReturnValue(true, defVal);
        }
    }

    void mouseEnter(const juce::MouseEvent& e) override
    {
        juce::Slider::mouseEnter(e);
        repaint();
    }

    void mouseExit(const juce::MouseEvent& e) override
    {
        juce::Slider::mouseExit(e);
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown())
        {
            showTextEntry();
            return;
        }
        juce::Slider::mouseDown(e);
        repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        juce::Slider::mouseUp(e);
        repaint();
    }

private:
    void showTextEntry()
    {
        auto editor = std::make_unique<juce::TextEditor>();
        editor->setSize(102, 26);
        editor->setFont(AnatomyColors::monoFont(11.5f, true));
        editor->setJustification(juce::Justification::centred);
        editor->setColour(juce::TextEditor::backgroundColourId, AnatomyColors::scopeBg);
        editor->setColour(juce::TextEditor::textColourId, AnatomyColors::text);
        editor->setColour(juce::TextEditor::outlineColourId, AnatomyColors::panelLine);
        editor->setColour(juce::TextEditor::focusedOutlineColourId,
                          findColour(juce::Slider::rotarySliderFillColourId).withAlpha(0.85f));
        editor->setInputRestrictions(12, "0123456789.-");
        editor->setText(juce::String(getValue(), 2), juce::dontSendNotification);
        editor->setSelectAllWhenFocused(true);
        editor->setWantsKeyboardFocus(true);

        auto* edPtr = editor.get();
        auto& box = juce::CallOutBox::launchAsynchronously(std::move(editor),
                                                           getScreenBounds(), nullptr);

        edPtr->onReturnKey = [this, edPtr, &box]
        {
            const double v = edPtr->getText().getDoubleValue();
            setValue(v, juce::sendNotificationSync);
            box.dismiss();
        };
        edPtr->onEscapeKey = [&box] { box.dismiss(); };
        edPtr->onFocusLost = [&box] { box.dismiss(); };

        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<juce::TextEditor>(edPtr)]
        {
            if (safe != nullptr) safe->grabKeyboardFocus();
        });
    }
};
