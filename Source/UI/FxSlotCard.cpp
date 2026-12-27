// ==========================================
// File: FxSlotCard.cpp
// ==========================================
#include "FxSlotCard.h"

FxSlotCard::FxSlotCard(AnatomyAudioProcessor& processor, int slotIndex,
                       std::function<void(int, int)> onSwapCallback,
                       std::function<void(int)> onSelectCallback,
                       std::function<void()> onTypeChangedCallback)
    : proc(processor), slot(slotIndex),
      onSwap(std::move(onSwapCallback)),
      onSelect(std::move(onSelectCallback)),
      onTypeChanged(std::move(onTypeChangedCallback))
{
    // タイプ選択コンボボックス
    typeBox.addItem("None", 1);
    typeBox.addItem("Saturation", 2);
    typeBox.addItem("BitCrusher", 3);
    typeBox.addItem("Noise", 4);
    typeBox.addItem("OTT", 5);
    typeBox.addItem("Glue Comp", 6);
    typeBox.addItem("Limiter", 7);
    typeBox.addItem("Transient Shaper", 8);
    typeBox.addItem("AP_Filter", 9);
    typeBox.setSelectedId(1, juce::dontSendNotification);

    typeBox.onChange = [this]
    {
        setEffectType(getEffectType());
        if (onSelect != nullptr) onSelect(slot);
        if (onTypeChanged != nullptr) onTypeChanged();
    };
    addAndMakeVisible(typeBox);

    // AMOUNT (DRY/WET) ノブ
    amountKnob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    amountKnob.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    amountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::accentFull);
    amountKnob.setPopupDisplayEnabled(true, true, this);
    amountKnob.setEnabled(false);
    addAndMakeVisible(amountKnob);

    amountLabel.setText("AMOUNT", juce::dontSendNotification);
    amountLabel.setJustificationType(juce::Justification::centred);
    amountLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    amountLabel.setColour(juce::Label::textColourId, AnatomyColors::textDim);
    addAndMakeVisible(amountLabel);

    // OTTx2 Stage 2 コントロール
    s2AmountKnob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    s2AmountKnob.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    s2AmountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::babyBlue);
    s2AmountKnob.setPopupDisplayEnabled(true, true, this);
    s2AmountKnob.setVisible(false);
    addChildComponent(s2AmountKnob);

    s2AmountLabel.setText("S2 DEPTH", juce::dontSendNotification);
    s2AmountLabel.setJustificationType(juce::Justification::centred);
    s2AmountLabel.setFont(juce::Font(juce::FontOptions(9.0f, juce::Font::bold)));
    s2AmountLabel.setColour(juce::Label::textColourId, AnatomyColors::babyBlue.withAlpha(0.85f));
    s2AmountLabel.setVisible(false);
    addChildComponent(s2AmountLabel);

    s2ToggleBtn.setButtonText("S2 ON");
    s2ToggleBtn.setClickingTogglesState(true);
    s2ToggleBtn.setColour(juce::TextButton::buttonOnColourId, AnatomyColors::babyBlue);
    s2ToggleBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(AnatomyColors::babyBlue));
    s2ToggleBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
    s2ToggleBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim.withAlpha(0.85f));
    s2ToggleBtn.setVisible(false);
    addChildComponent(s2ToggleBtn);
}

juce::String FxSlotCard::getPrefix() const
{
    return (currentRoute == TargetRoute::Transient) ? "trans" :
           (currentRoute == TargetRoute::Tonal)     ? "tonal" :
           (currentRoute == TargetRoute::Layer)     ? "layer" : "full";
}

void FxSlotCard::setTargetRoute(TargetRoute r)
{
    currentRoute = r;
    updateFromRoute();
}

void FxSlotCard::updateFromRoute()
{
    juce::String pre = getPrefix();
    const auto& order = proc.getEffectOrder(currentRoute);

    if (slot < (int)order.size())
    {
        int fxType = order[(size_t)slot];
        typeBox.setSelectedId(fxType + 2, juce::dontSendNotification);
        setEffectType(fxType);
    }
    else
    {
        typeBox.setSelectedId(1, juce::dontSendNotification); // 1 = None
        setEffectType(-1);
    }
}

void FxSlotCard::setEffectType(int fxType)
{
    amountAttachment.reset(); // 既存のアタッチメントを解除
    s2AmountAttachment.reset();
    s2ToggleAttachment.reset();

    typeBox.setSelectedId(fxType >= 0 ? fxType + 2 : 1, juce::dontSendNotification);

    if (fxType == 3) // OTT (OTTx2 デュアルステージ)
    {
        juce::String pre = getPrefix();
        amountLabel.setText("S1 DEPTH", juce::dontSendNotification);
        amountLabel.setFont(juce::Font(juce::FontOptions(9.0f, juce::Font::bold)));
        amountLabel.setColour(juce::Label::textColourId, AnatomyColors::peach.withAlpha(0.9f));
        amountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::peach);
        amountKnob.setEnabled(true);
        amountKnob.setAlpha(1.0f);

        if (proc.apvts.getParameter(pre + "OttDepth") != nullptr)
        {
            amountKnob.bindDefaultFromParameter(proc.apvts.getParameter(pre + "OttDepth"));
            amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                proc.apvts, pre + "OttDepth", amountKnob);
        }

        s2AmountLabel.setText("S2 DEPTH", juce::dontSendNotification);
        s2AmountLabel.setColour(juce::Label::textColourId, AnatomyColors::babyBlue.withAlpha(0.85f));
        s2AmountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::babyBlue);
        s2AmountKnob.setVisible(true);
        s2AmountKnob.setEnabled(true);
        s2AmountKnob.setAlpha(1.0f);
        s2AmountLabel.setVisible(true);
        s2ToggleBtn.setClickingTogglesState(true);
        s2ToggleBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        s2ToggleBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim.withAlpha(0.85f));
        s2ToggleBtn.setColour(juce::TextButton::buttonOnColourId, AnatomyColors::babyBlue);
        s2ToggleBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(AnatomyColors::babyBlue));
        s2ToggleBtn.setVisible(true);

        if (proc.apvts.getParameter(pre + "Ott2Depth") != nullptr)
        {
            s2AmountKnob.bindDefaultFromParameter(proc.apvts.getParameter(pre + "Ott2Depth"));
            s2AmountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                proc.apvts, pre + "Ott2Depth", s2AmountKnob);
        }
        if (proc.apvts.getParameter(pre + "Ott2On") != nullptr)
        {
            s2ToggleAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                proc.apvts, pre + "Ott2On", s2ToggleBtn);
        }
        s2ToggleBtn.onClick = [this] {
            s2ToggleBtn.setButtonText(s2ToggleBtn.getToggleState() ? "S2 ON" : "S2 OFF");
        };
        if (auto* p = proc.apvts.getRawParameterValue(pre + "Ott2On"))
            s2ToggleBtn.setButtonText(p->load() >= 0.5f ? "S2 ON" : "S2 OFF");
    }
    else if (fxType == 7) // AP_Filter (2ノブ: FREQ + AMOUNT, 中央: x1/x2/x4 サイクルボタン)
    {
        juce::String pre = getPrefix();
        amountLabel.setText("FREQ", juce::dontSendNotification);
        amountLabel.setFont(juce::Font(juce::FontOptions(9.0f, juce::Font::bold)));
        amountLabel.setColour(juce::Label::textColourId, AnatomyColors::mint.withAlpha(0.92f));
        amountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::mint);
        amountKnob.setEnabled(true);
        amountKnob.setAlpha(1.0f);

        if (proc.apvts.getParameter(pre + "ApFreq") != nullptr)
        {
            amountKnob.bindDefaultFromParameter(proc.apvts.getParameter(pre + "ApFreq"));
            amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                proc.apvts, pre + "ApFreq", amountKnob);
        }

        s2AmountLabel.setText("AMOUNT", juce::dontSendNotification);
        s2AmountLabel.setColour(juce::Label::textColourId, AnatomyColors::accentFull.withAlpha(0.92f));
        s2AmountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::accentFull);
        s2AmountKnob.setVisible(true);
        s2AmountKnob.setEnabled(true);
        s2AmountKnob.setAlpha(1.0f);
        s2AmountLabel.setVisible(true);

        if (proc.apvts.getParameter(pre + "ApAmount") != nullptr)
        {
            s2AmountKnob.bindDefaultFromParameter(proc.apvts.getParameter(pre + "ApAmount"));
            s2AmountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                proc.apvts, pre + "ApAmount", s2AmountKnob);
        }

        s2ToggleBtn.setClickingTogglesState(false);
        s2ToggleBtn.setToggleState(false, juce::dontSendNotification);
        s2ToggleBtn.setVisible(true);
        s2ToggleBtn.onClick = [this] {
            juce::String pfx = getPrefix();
            if (auto* param = proc.apvts.getParameter(pfx + "ApMode"))
            {
                const int cur = juce::roundToInt(param->convertFrom0to1(param->getValue()));
                const int next = (cur + 1) % 3;
                param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(next)));
                syncDynamicIndicators();
            }
        };
        syncDynamicIndicators();
    }
    else if (fxType >= 0 && fxType < AnatomyAudioProcessor::kNumEffects)
    {
        s2AmountKnob.setVisible(false);
        s2AmountLabel.setVisible(false);
        s2ToggleBtn.setVisible(false);

        amountLabel.setText("AMOUNT", juce::dontSendNotification);
        amountLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
        amountLabel.setColour(juce::Label::textColourId, AnatomyColors::textDim);
        amountKnob.setColour(juce::Slider::rotarySliderFillColourId, AnatomyColors::accentFull);

        juce::String pre = getPrefix();
        juce::String mixParamId;
        switch (fxType)
        {
            case 0: mixParamId = pre + "SatMix"; break;
            case 1: mixParamId = pre + "BcMix"; break;
            case 2: mixParamId = pre + "NsMix"; break;
            case 4: mixParamId = pre + "GlueDepth"; break;
            case 5: mixParamId = pre + "LimMix"; break;
            case 6: mixParamId = pre + "TsMix"; break;
        }

        amountKnob.setEnabled(true);
        amountKnob.setAlpha(1.0f);
        if (proc.apvts.getParameter(mixParamId) != nullptr)
        {
            amountKnob.bindDefaultFromParameter(proc.apvts.getParameter(mixParamId));
            amountAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                proc.apvts, mixParamId, amountKnob);
        }
    }
    else
    {
        s2AmountKnob.setVisible(false);
        s2AmountLabel.setVisible(false);
        s2ToggleBtn.setVisible(false);

        amountLabel.setText("AMOUNT", juce::dontSendNotification);
        amountLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
        amountLabel.setColour(juce::Label::textColourId, AnatomyColors::textDim);
        amountKnob.setEnabled(false);
        amountKnob.setValue(0.0, juce::dontSendNotification);
        amountKnob.setAlpha(0.35f);
    }

    resized();
    repaint();
}

void FxSlotCard::updateThemeColors()
{
    typeBox.setColour(juce::ComboBox::backgroundColourId, AnatomyColors::scopeBg);
    typeBox.setColour(juce::ComboBox::textColourId, AnatomyColors::text);
    typeBox.setColour(juce::ComboBox::outlineColourId, AnatomyColors::panelLine);
    setEffectType(getEffectType());
}

void FxSlotCard::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const int fxType = getEffectType();
    const bool hasFx = (fxType >= 0);

    const juce::Colour routeAccent = (currentRoute == TargetRoute::Transient) ? AnatomyColors::accentTransient :
                                     (currentRoute == TargetRoute::Tonal)     ? AnatomyColors::accentTonal :
                                     (currentRoute == TargetRoute::Layer)     ? AnatomyColors::peach :
                                                                                AnatomyColors::accentFull;

    if (hasFx)
    {
        AnatomyDraw::drawChassisPanel(g, bounds, routeAccent, selected, 5.5f);

        // 非選択時でも有効モジュールは上端に細い通電バー
        if (!selected)
        {
            g.setColour(routeAccent.withAlpha(0.55f));
            g.fillRect(bounds.getX() + 6.0f, bounds.getY() + 0.5f, bounds.getWidth() - 12.0f, 1.5f);
        }
    }
    else
    {
        // 空スロット: 暗いリセスドベイ + 破線ボーダー
        AnatomyDraw::drawRecessedWell(g, bounds, 5.5f);
        juce::Path p;
        p.addRoundedRectangle(bounds.reduced(0.8f), 5.5f);
        const float dash[2] = { 4.0f, 3.5f };
        juce::PathStrokeType stroke(selected ? 1.25f : 0.9f);
        juce::Path dashed;
        stroke.createDashedStroke(dashed, p, dash, 2);
        g.setColour(selected ? routeAccent.withAlpha(0.75f) : AnatomyColors::panelLine.withAlpha(0.75f));
        g.fillPath(dashed);
    }

    if (dragOver)
    {
        g.setColour(AnatomyColors::mint.withAlpha(0.95f));
        g.drawRoundedRectangle(bounds.reduced(0.75f), 5.5f, 2.0f);
    }

    // ヘッダーバー (ドラッグハンドル領域)
    g.setColour(hasFx ? (AnatomyColors::isLight ? AnatomyColors::knobTrack.withAlpha(0.32f) : AnatomyColors::scopeBg.withAlpha(0.65f))
                      : (AnatomyColors::isLight ? AnatomyColors::knobTrack.withAlpha(0.20f) : juce::Colours::black.withAlpha(0.25f)));
    g.fillRoundedRectangle(bounds.withHeight(21.0f).reduced(1.0f, 1.0f), 4.5f);

    // 稼働ステータス LED
    const float ledX = 9.0f;
    const float ledY = 10.5f;
    if (hasFx)
    {
        g.setColour(routeAccent.withAlpha(0.35f));
        g.fillEllipse(ledX - 3.8f, ledY - 3.8f, 7.6f, 7.6f);
        g.setColour(routeAccent);
        g.fillEllipse(ledX - 2.0f, ledY - 2.0f, 4.0f, 4.0f);
    }
    else
    {
        g.setColour(AnatomyColors::textDim.withAlpha(0.35f));
        g.drawEllipse(ledX - 2.0f, ledY - 2.0f, 4.0f, 4.0f, 0.9f);
    }

    // スロット番号 (等幅 01..06)
    g.setColour(selected ? AnatomyColors::emphasisColour(routeAccent, 0.15f)
                         : (hasFx ? AnatomyColors::text.withAlpha(0.88f) : AnatomyColors::textDim.withAlpha(0.65f)));
    g.setFont(AnatomyColors::monoFont(9.5f, true));
    g.drawText("S0" + juce::String(slot + 1), 16, 2, 46, 17, juce::Justification::centredLeft);

    // 6点ローレット・ドラッグハンドル (⋮⋮)
    g.setColour(AnatomyColors::textDim.withAlpha(hasFx ? 0.72f : 0.35f));
    const float hx = bounds.getWidth() - 16.0f;
    for (int col = 0; col < 2; ++col)
        for (int row = 0; row < 3; ++row)
            g.fillEllipse(hx + static_cast<float>(col) * 4.2f, 5.5f + static_cast<float>(row) * 3.8f, 1.8f, 1.8f);
}

void FxSlotCard::syncDynamicIndicators()
{
    const int fxType = getEffectType();
    if (fxType == 7)
    {
        juce::String pre = getPrefix();
        int modeIdx = 0;
        if (auto* p = proc.apvts.getRawParameterValue(pre + "ApMode"))
            modeIdx = juce::roundToInt(p->load(std::memory_order_relaxed));

        const juce::String nextTxt = (modeIdx == 2) ? "x4" : ((modeIdx == 1) ? "x2" : "x1");
        if (s2ToggleBtn.getButtonText() != nextTxt)
        {
            s2ToggleBtn.setButtonText(nextTxt);
            const juce::Colour bgCol = (modeIdx == 2) ? AnatomyColors::rose.withAlpha(0.85f)
                                     : ((modeIdx == 1) ? AnatomyColors::peach.withAlpha(0.85f)
                                                       : AnatomyColors::knobTrack);
            const juce::Colour txtCol = (modeIdx == 0) ? AnatomyColors::text : AnatomyColors::contrastTextFor(bgCol);
            s2ToggleBtn.setColour(juce::TextButton::buttonColourId, bgCol);
            s2ToggleBtn.setColour(juce::TextButton::textColourOffId, txtCol);
            s2ToggleBtn.repaint();
        }
    }
    else if (fxType == 3)
    {
        juce::String pre = getPrefix();
        if (auto* p = proc.apvts.getRawParameterValue(pre + "Ott2On"))
        {
            const juce::String nextTxt = (p->load(std::memory_order_relaxed) >= 0.5f) ? "S2 ON" : "S2 OFF";
            if (s2ToggleBtn.getButtonText() != nextTxt)
                s2ToggleBtn.setButtonText(nextTxt);
        }
    }
}

void FxSlotCard::resized()
{
    typeBox.setBounds(8, 28, getWidth() - 16, 22);

    int fxType = getEffectType();
    if (fxType == 3 || fxType == 7) // OTT (S1/S2) または AP_Filter (FREQ + AMOUNT)
    {
        const int knobSize = 42;
        const int s1X = 14;
        const int s2X = getWidth() - 14 - knobSize;
        const int knobY = 54;

        amountKnob.setBounds(s1X, knobY, knobSize, knobSize);
        amountLabel.setBounds(s1X - 6, knobY + knobSize + 2, knobSize + 12, 12);

        s2AmountKnob.setBounds(s2X, knobY, knobSize, knobSize);
        s2AmountLabel.setBounds(s2X - 6, knobY + knobSize + 2, knobSize + 12, 12);

        const int btnW = 46;
        s2ToggleBtn.setBounds((getWidth() - btnW) / 2, knobY + 12, btnW, 18);
    }
    else
    {
        amountKnob.setBounds((getWidth() - 48) / 2, 54, 48, 48);
        amountLabel.setBounds(0, 102, getWidth(), 12);
    }
}

void FxSlotCard::mouseDown(const juce::MouseEvent&)
{
    if (onSelect != nullptr) onSelect(slot);
}

void FxSlotCard::mouseDrag(const juce::MouseEvent& e)
{
    if (e.mouseDownPosition.getY() <= 24.0f)
    {
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this))
        {
            if (!container->isDragAndDropActive())
            {
                juce::Image dragImage(juce::Image::ARGB, getWidth(), 24, true);
                juce::Graphics dg(dragImage);
                dg.setColour(AnatomyColors::accentFull.withAlpha(0.88f));
                dg.fillRoundedRectangle(dragImage.getBounds().toFloat(), 4.0f);
                dg.setColour(AnatomyColors::contrastTextFor(AnatomyColors::accentFull));
                dg.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
                dg.drawText("SLOT " + juce::String(slot + 1) + " : " + typeBox.getText(),
                            dragImage.getBounds(), juce::Justification::centred);

                container->startDragging(juce::var(slot), this, dragImage, true);
            }
        }
    }
}

bool FxSlotCard::isInterestedInDragSource(const SourceDetails& details)
{
    return details.description.isInt() && (int)details.description != slot;
}

void FxSlotCard::itemDropped(const SourceDetails& details)
{
    dragOver = false;
    repaint();
    if (onSwap != nullptr && details.description.isInt())
        onSwap((int)details.description, slot);
}
