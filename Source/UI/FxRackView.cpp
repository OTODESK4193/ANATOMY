// ==========================================
// File: FxRackView.cpp
// ==========================================
#include "FxRackView.h"

namespace
{
    constexpr int kHeaderH = 24;
    constexpr int kCardY   = 29;
    constexpr int kCardH   = 112;
    constexpr int kDetailY = 147;
}

FxRackView::FxRackView(AnatomyAudioProcessor& p) : proc(p)
{
    // 全レーンのスロットを初期化 (-1 = None)
    for (int r = 0; r < 4; ++r)
        for (int s = 0; s < kNumSlots; ++s)
            laneSlotTypes[(size_t)r][(size_t)s] = -1;

    // プロセッサのスロット配置 (既定 S06 Limiter / 復元済みレイアウト) をそのまま展開
    for (int r = 0; r < 4; ++r)
    {
        TargetRoute rt = (r == 0) ? TargetRoute::Transient :
                         (r == 1) ? TargetRoute::Tonal :
                         (r == 2) ? TargetRoute::FullMix : TargetRoute::Layer;
        laneSlotTypes[(size_t)r] = proc.getLaneSlotLayout(rt);
    }

    // タブボタン設定
    auto styleTab = [this](juce::TextButton& b, juce::Colour c) {
        b.setClickingTogglesState(false);
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        addAndMakeVisible(b);
    };

    styleTab(btnTabTransient, AnatomyColors::accentTransient);
    styleTab(btnTabTonal,     AnatomyColors::accentTonal);
    styleTab(btnTabFullMix,   AnatomyColors::accentFull);
    styleTab(btnTabLayer,     AnatomyColors::peach);

    btnTabTransient.onClick = [this] { setTargetRoute(TargetRoute::Transient); if (onRouteTabChanged) onRouteTabChanged(TargetRoute::Transient); };
    btnTabTonal.onClick     = [this] { setTargetRoute(TargetRoute::Tonal);     if (onRouteTabChanged) onRouteTabChanged(TargetRoute::Tonal); };
    btnTabFullMix.onClick   = [this] { setTargetRoute(TargetRoute::FullMix);   if (onRouteTabChanged) onRouteTabChanged(TargetRoute::FullMix); };
    btnTabLayer.onClick     = [this] { setTargetRoute(TargetRoute::Layer);     if (onRouteTabChanged) onRouteTabChanged(TargetRoute::Layer); };

    // 6スロットカード生成
    for (int i = 0; i < kNumSlots; ++i)
    {
        cards[(size_t)i] = std::make_unique<FxSlotCard>(proc, i,
            [this](int a, int b) { swapSlots(a, b); },
            [this](int s) { selectSlot(s); },
            [this, i] { handleSlotTypeChanged(i); });
        addAndMakeVisible(*cards[(size_t)i]);
    }

    // OTT BANDS ボタン初期化
    ottBandsBtn.setClickingTogglesState(true);
    ottBandsBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
    ottBandsBtn.setColour(juce::TextButton::buttonOnColourId, AnatomyColors::accentFull.withAlpha(0.7f));
    ottBandsBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
    ottBandsBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::text);
    ottBandsBtn.onClick = [this] {
        juce::Component::SafePointer<FxRackView> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->showOttBands = safeThis->ottBandsBtn.getToggleState();
            safeThis->rebuildDetails();
        });
    };

    // OTT LO/MI/HI ボタン
    juce::StringArray bNames{ "LO", "MI", "HI" };
    for (int i = 0; i < 3; ++i)
    {
        ottBandSelectBtns[i].setButtonText(bNames[i]);
        ottBandSelectBtns[i].setClickingTogglesState(true);
        ottBandSelectBtns[i].setRadioGroupId(300);
        ottBandSelectBtns[i].setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        ottBandSelectBtns[i].setColour(juce::TextButton::buttonOnColourId, AnatomyColors::accentFull);
        ottBandSelectBtns[i].setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        ottBandSelectBtns[i].setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(AnatomyColors::accentFull));
        ottBandSelectBtns[i].onClick = [this, i] {
            juce::Component::SafePointer<FxRackView> safeThis(this);
            juce::MessageManager::callAsync([safeThis, i] {
                if (safeThis == nullptr) return;
                safeThis->selectedOttBand = i;
                safeThis->rebuildDetails();
            });
        };
    }
    ottBandSelectBtns[0].setToggleState(true, juce::dontSendNotification);

    // OTT STAGE 1 / STAGE 2 切り替えボタン
    juce::StringArray stageNames{ "STAGE 1", "STAGE 2" };
    for (int i = 0; i < 2; ++i)
    {
        ottStageBtns[i].setButtonText(stageNames[i]);
        ottStageBtns[i].setClickingTogglesState(true);
        ottStageBtns[i].setRadioGroupId(350);
        ottStageBtns[i].setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        const juce::Colour stCol = (i == 0 ? AnatomyColors::peach : AnatomyColors::babyBlue);
        ottStageBtns[i].setColour(juce::TextButton::buttonOnColourId, stCol);
        ottStageBtns[i].setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        ottStageBtns[i].setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(stCol));
        ottStageBtns[i].onClick = [this, i] {
            juce::Component::SafePointer<FxRackView> safeThis(this);
            juce::MessageManager::callAsync([safeThis, i] {
                if (safeThis == nullptr) return;
                safeThis->selectedOttStage = i;
                safeThis->rebuildDetails();
            });
        };
    }
    ottStageBtns[0].setToggleState(true, juce::dontSendNotification);

    setTargetRoute(TargetRoute::Transient);
}

juce::String FxRackView::getPrefix() const
{
    return (activeRoute == TargetRoute::Transient) ? "trans" :
           (activeRoute == TargetRoute::Tonal)     ? "tonal" : 
           (activeRoute == TargetRoute::Layer)     ? "layer" : "full";
}

void FxRackView::setTargetRoute(TargetRoute route)
{
    activeRoute = route;

    auto styleTabState = [](juce::TextButton& b, bool active, juce::Colour accent) {
        b.setToggleState(active, juce::dontSendNotification);
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::scopeBg);
        b.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(AnatomyColors::isLight ? 0.18f : 0.26f));
        b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        b.setColour(juce::TextButton::textColourOnId, AnatomyColors::emphasisColour(accent, 0.18f));
    };

    styleTabState(btnTabTransient, route == TargetRoute::Transient, AnatomyColors::accentTransient);
    styleTabState(btnTabTonal,     route == TargetRoute::Tonal,     AnatomyColors::accentTonal);
    styleTabState(btnTabLayer,     route == TargetRoute::Layer,     AnatomyColors::peach);
    styleTabState(btnTabFullMix,   route == TargetRoute::FullMix,   AnatomyColors::accentFull);

    updateAllCardStates();
    selectSlot(0);
    repaint();
}

void FxRackView::updateThemeColors()
{
    auto styleTabState = [](juce::TextButton& b, bool active, juce::Colour accent) {
        b.setToggleState(active, juce::dontSendNotification);
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::scopeBg);
        b.setColour(juce::TextButton::buttonOnColourId, accent.withAlpha(AnatomyColors::isLight ? 0.18f : 0.26f));
        b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        b.setColour(juce::TextButton::textColourOnId, AnatomyColors::emphasisColour(accent, 0.18f));
    };

    styleTabState(btnTabTransient, activeRoute == TargetRoute::Transient, AnatomyColors::accentTransient);
    styleTabState(btnTabTonal,     activeRoute == TargetRoute::Tonal,     AnatomyColors::accentTonal);
    styleTabState(btnTabLayer,     activeRoute == TargetRoute::Layer,     AnatomyColors::peach);
    styleTabState(btnTabFullMix,   activeRoute == TargetRoute::FullMix,   AnatomyColors::accentFull);

    ottBandsBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
    ottBandsBtn.setColour(juce::TextButton::buttonOnColourId, AnatomyColors::accentFull.withAlpha(0.82f));
    ottBandsBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
    ottBandsBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(AnatomyColors::accentFull));

    for (int i = 0; i < 3; ++i)
    {
        ottBandSelectBtns[i].setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        ottBandSelectBtns[i].setColour(juce::TextButton::buttonOnColourId, AnatomyColors::accentFull);
        ottBandSelectBtns[i].setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        ottBandSelectBtns[i].setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(AnatomyColors::accentFull));
    }
    for (int i = 0; i < 2; ++i)
    {
        const juce::Colour stCol = (i == 0 ? AnatomyColors::peach : AnatomyColors::babyBlue);
        ottStageBtns[i].setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        ottStageBtns[i].setColour(juce::TextButton::buttonOnColourId, stCol);
        ottStageBtns[i].setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        ottStageBtns[i].setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(stCol));
    }

    for (auto& c : cards)
        if (c != nullptr) c->updateThemeColors();

    rebuildDetails();
    repaint();
}

int FxRackView::getSlotEffectType(int slot) const
{
    if (slot >= 0 && slot < kNumSlots)
    {
        int routeIdx = (activeRoute == TargetRoute::Transient) ? 0 :
                       (activeRoute == TargetRoute::Tonal)     ? 1 :
                       (activeRoute == TargetRoute::Layer)     ? 3 : 2;
        return laneSlotTypes[(size_t)routeIdx][(size_t)slot];
    }
    return -1;
}

void FxRackView::selectSlot(int slot)
{
    selectedSlot = juce::jlimit(0, kNumSlots - 1, slot);
    for (int i = 0; i < kNumSlots; ++i)
        cards[(size_t)i]->setSelected(i == selectedSlot);
    rebuildDetails();
    repaint();
}

void FxRackView::swapSlots(int a, int b)
{
    if (a == b || a < 0 || b < 0 || a >= kNumSlots || b >= kNumSlots)
        return;

    int routeIdx = (activeRoute == TargetRoute::Transient) ? 0 :
                   (activeRoute == TargetRoute::Tonal)     ? 1 :
                   (activeRoute == TargetRoute::Layer)     ? 3 : 2;

    std::swap(laneSlotTypes[(size_t)routeIdx][(size_t)a], laneSlotTypes[(size_t)routeIdx][(size_t)b]);
    updateAllCardStates();

    // アクティブ順序を更新
    std::vector<int> newOrder;
    for (int i = 0; i < kNumSlots; ++i)
    {
        int t = laneSlotTypes[(size_t)routeIdx][(size_t)i];
        if (t >= 0 && t < AnatomyAudioProcessor::kNumEffects)
        {
            if (std::find(newOrder.begin(), newOrder.end(), t) == newOrder.end())
                newOrder.push_back(t);
        }
    }
    proc.setLaneSlotLayout(activeRoute, laneSlotTypes[(size_t)routeIdx]);
    proc.updateRouteOrder(activeRoute, newOrder);
    selectSlot(b);
}

void FxRackView::handleSlotTypeChanged(int slot)
{
    int routeIdx = (activeRoute == TargetRoute::Transient) ? 0 :
                   (activeRoute == TargetRoute::Tonal)     ? 1 :
                   (activeRoute == TargetRoute::Layer)     ? 3 : 2;

    int newType = cards[(size_t)slot]->getEffectType(); // -1..7
    laneSlotTypes[(size_t)routeIdx][(size_t)slot] = newType;

    // スロット1〜6を順に走査し、アクティブなエフェクト順序を生成
    std::vector<int> newOrder;
    for (int i = 0; i < kNumSlots; ++i)
    {
        int t = laneSlotTypes[(size_t)routeIdx][(size_t)i];
        if (t >= 0 && t < AnatomyAudioProcessor::kNumEffects)
        {
            if (std::find(newOrder.begin(), newOrder.end(), t) == newOrder.end())
                newOrder.push_back(t);
        }
    }

    // エフェクトのactive状態更新
    for (int i = 0; i < AnatomyAudioProcessor::kNumEffects; ++i)
    {
        bool inChain = std::find(newOrder.begin(), newOrder.end(), i) != newOrder.end();
        AudioEffect* fx = nullptr;
        if (activeRoute == TargetRoute::Transient)      fx = proc.getTransientPoolInstance(i);
        else if (activeRoute == TargetRoute::Tonal)     fx = proc.getTonalPoolInstance(i);
        else if (activeRoute == TargetRoute::FullMix)   fx = proc.getFullMixPoolInstance(i);
        else if (activeRoute == TargetRoute::Layer)     fx = proc.getLayerPoolInstance(i);
        if (fx != nullptr) fx->setActive(inChain);
    }

    proc.setLaneSlotLayout(activeRoute, laneSlotTypes[(size_t)routeIdx]);
    proc.updateRouteOrder(activeRoute, newOrder);
    rebuildDetails();
}

void FxRackView::updateAllCardStates()
{
    int routeIdx = (activeRoute == TargetRoute::Transient) ? 0 :
                   (activeRoute == TargetRoute::Tonal)     ? 1 :
                   (activeRoute == TargetRoute::Layer)     ? 3 : 2;

    for (int i = 0; i < kNumSlots; ++i)
    {
        cards[(size_t)i]->setTargetRoute(activeRoute);
        cards[(size_t)i]->setEffectType(laneSlotTypes[(size_t)routeIdx][(size_t)i]);
    }
}

void FxRackView::synchronizeDetailsFromParameters()
{
    for (int i = 0; i < kNumSlots; ++i)
        if (cards[(size_t)i] != nullptr)
            cards[(size_t)i]->syncDynamicIndicators();

    const int fxType = getSlotEffectType(selectedSlot);
    if (fxType < 0 || fxType >= AnatomyAudioProcessor::kNumEffects)
        return;

    const juce::String pre = getPrefix();
    const juce::Colour accent = (activeRoute == TargetRoute::Transient) ? AnatomyColors::accentTransient :
                                (activeRoute == TargetRoute::Tonal)     ? AnatomyColors::accentTonal :
                                (activeRoute == TargetRoute::Layer)     ? AnatomyColors::peach :
                                                                          AnatomyColors::accentFull;

    auto readRaw = [&](const juce::String& suffix, float fallback = 0.0f) -> float {
        if (auto* p = proc.apvts.getRawParameterValue(pre + suffix))
            return p->load(std::memory_order_relaxed);
        return fallback;
    };

    if (fxType == 7)
    {
        const float freq  = readRaw("ApFreq", 200.0f);
        const int amount  = juce::roundToInt(readRaw("ApAmount", 8.0f));
        const float pinch = readRaw("ApPinch", 0.707f);
        const int modeIdx = juce::roundToInt(readRaw("ApMode", 0.0f));
        apGroupDelayView.setParameters(freq, amount, pinch, modeIdx, accent);
        return;
    }

    // レーン・スロット種別・OTTステージ切替時は動的メーターの残像をクリア
    const int routeIdx = (activeRoute == TargetRoute::Transient) ? 0 :
                         (activeRoute == TargetRoute::Tonal)     ? 1 :
                         (activeRoute == TargetRoute::Layer)     ? 3 : 2;
    if (routeIdx != lastMeterRouteIdx || fxType != lastMeterFxType || selectedOttStage != lastMeterOttStage)
    {
        resetLiveMeters();
        lastMeterRouteIdx = routeIdx;
        lastMeterFxType   = fxType;
        lastMeterOttStage = selectedOttStage;
    }

    auto getPoolInstance = [&](int fxIdx) -> AudioEffect* {
        if (activeRoute == TargetRoute::Transient) return proc.getTransientPoolInstance(fxIdx);
        if (activeRoute == TargetRoute::Tonal)     return proc.getTonalPoolInstance(fxIdx);
        if (activeRoute == TargetRoute::Layer)     return proc.getLayerPoolInstance(fxIdx);
        return proc.getFullMixPoolInstance(fxIdx);
    };

    FxMeterDisplay::State st;
    st.fxType = fxType;
    st.accent = accent;

    switch (fxType)
    {
        case 0: // Saturation
            st.modeA = juce::roundToInt(readRaw("SatType", 0.0f));
            st.p[0]  = readRaw("SatDrive", 1.0f);
            st.p[1]  = readRaw("SatTrim", 0.0f);
            st.p[2]  = readRaw("SatPre", 20.0f);
            st.p[3]  = readRaw("SatMix", 0.0f);
            break;
        case 1: // BitCrusher
            st.p[0] = readRaw("BcBits", 16.0f);
            st.p[1] = readRaw("BcDown", 1.0f);
            st.p[2] = readRaw("BcJitter", 0.0f);
            st.p[3] = readRaw("BcMix", 0.0f);
            break;
        case 2: // Noise
            st.modeA = juce::roundToInt(readRaw("NsType", 0.0f));
            st.p[0]  = readRaw("NsDecay", 100.0f);
            st.p[1]  = readRaw("NsGain", 0.0f);
            st.p[2]  = readRaw("NsAttack", 0.0f);
            st.p[3]  = readRaw("NsBpFreq", 0.0f);
            st.p[4]  = readRaw("NsMix", 0.0f);
            break;
        case 3: // OTT
        {
            st.modeA = selectedOttStage;
            st.modeB = selectedOttBand;
            st.flagA = showOttBands;
            const juce::String sp = (selectedOttStage == 0) ? "Ott" : "Ott2";
            st.p[0] = readRaw(sp + "LowUp",   60.0f);
            st.p[1] = readRaw(sp + "MidUp",   40.0f);
            st.p[2] = readRaw(sp + "HighUp",  15.0f);
            st.p[3] = readRaw(sp + "LowDown", 75.0f);
            st.p[4] = readRaw(sp + "MidDown", 70.0f);
            st.p[5] = readRaw(sp + "HighDown",60.0f);
            st.p[6] = readRaw(sp + "LowGain", 0.0f);
            st.p[7] = readRaw(sp + "MidGain", 0.0f);
            st.p[8] = readRaw(sp + "HighGain",0.0f);
            st.p[9] = readRaw(sp + "Depth",   0.0f);

            if (auto* ott = dynamic_cast<OTT_Multiband*>(getPoolInstance(3)))
            {
                const auto snap = ott->consumeMeterSnapshot(selectedOttStage);
                for (int b = 0; b < 3; ++b)
                {
                    dispOttEnvDb[(size_t)b] = (snap.envDb[b] >= dispOttEnvDb[(size_t)b])
                        ? snap.envDb[b]
                        : std::max(-60.0f, dispOttEnvDb[(size_t)b] - 2.2f);
                    const float targetG = snap.gainDb[b];
                    if (std::abs(targetG) >= std::abs(dispOttGainDb[(size_t)b]))
                        dispOttGainDb[(size_t)b] = targetG;
                    else
                        dispOttGainDb[(size_t)b] *= 0.84f;
                    if (std::abs(dispOttGainDb[(size_t)b]) < 0.05f)
                        dispOttGainDb[(size_t)b] = 0.0f;
                }
            }
            st.liveEnvDb  = dispOttEnvDb;
            st.liveGainDb = dispOttGainDb;
            break;
        }
        case 4: // Glue Comp
            st.p[0] = readRaw("GlueThr", -18.0f);
            st.p[1] = readRaw("GlueRatio", 2.0f);
            st.p[2] = readRaw("GlueAtk", 30.0f);
            st.p[3] = readRaw("GlueRel", 200.0f);
            st.p[4] = readRaw("GlueMkp", 0.0f);
            st.p[5] = readRaw("GlueDepth", 0.0f);
            if (auto* glue = dynamic_cast<GlueCompressor*>(getPoolInstance(4)))
            {
                float eDb = -60.0f, grDb = 0.0f;
                glue->consumeMeter(eDb, grDb);
                dispGlueEnvDb = (eDb >= dispGlueEnvDb) ? eDb : std::max(-60.0f, dispGlueEnvDb - 2.2f);
                dispGlueGrDb  = (grDb <= dispGlueGrDb) ? grDb : std::min(0.0f, dispGlueGrDb + 0.85f);
            }
            st.liveEnvDb[0]  = dispGlueEnvDb;
            st.liveGainDb[0] = dispGlueGrDb;
            break;
        case 5: // Limiter
            st.modeA = juce::roundToInt(readRaw("LimMode", 0.0f));
            st.p[0]  = readRaw("LimGain", 0.0f);
            st.p[1]  = readRaw("LimCeil", -0.1f);
            st.p[2]  = readRaw("LimMix", 0.0f);
            if (auto* lim = dynamic_cast<Limiter*>(getPoolInstance(5)))
            {
                float inDb = -60.0f, grDb = 0.0f;
                lim->consumeMeter(inDb, grDb);
                dispLimInDb = (inDb >= dispLimInDb) ? inDb : std::max(-60.0f, dispLimInDb - 2.2f);
                dispLimGrDb = (grDb <= dispLimGrDb) ? grDb : std::min(0.0f, dispLimGrDb + 0.90f);
            }
            st.liveEnvDb[0]  = dispLimInDb;
            st.liveGainDb[0] = dispLimGrDb;
            break;
        case 6: // Transient Shaper
            st.p[0] = readRaw("TsAttack", 0.0f);
            st.p[1] = readRaw("TsSustain", 0.0f);
            st.p[2] = readRaw("TsMix", 0.0f);
            break;
        default:
            break;
    }

    fxMeterDisplay.updateState(st);
}

void FxRackView::rebuildDetails()
{
    // 既存コントロールの破棄
    detailAttachments.clear();
    detailKnobs.clear();
    detailKnobLabels.clear();
    satTypeAttachment.reset();
    removeChildComponent(&satTypeCombo);
    removeChildComponent(&satTypeLabel);
    limModeAttachment.reset();
    removeChildComponent(&limModeCombo);
    removeChildComponent(&limModeLabel);
    noiseTypeButtons.clear();
    removeChildComponent(&ottBandsBtn);
    for (auto& b : ottBandSelectBtns) removeChildComponent(&b);
    ottPhaseModeAttachment.reset();
    removeChildComponent(&ottPhaseModeCombo);
    removeChildComponent(&ottPhaseModeLabel);
    ottXoverLinkAttachment.reset();
    removeChildComponent(&ottXoverLinkBtn);
    for (auto& b : ottStageBtns) removeChildComponent(&b);
    apModeAttachment.reset();
    apClipAttachment.reset();
    removeChildComponent(&apX2Btn);
    removeChildComponent(&apX4Btn);
    removeChildComponent(&apClipBtn);
    removeChildComponent(&apGroupDelayView);
    removeChildComponent(&fxMeterDisplay);

    int fxType = getSlotEffectType(selectedSlot);
    if (fxType < 0 || fxType >= AnatomyAudioProcessor::kNumEffects)
    {
        repaint();
        return;
    }

    juce::String pre = getPrefix();
    juce::Colour accent = (activeRoute == TargetRoute::Transient) ? AnatomyColors::accentTransient :
                          (activeRoute == TargetRoute::Tonal)     ? AnatomyColors::accentTonal :
                          (activeRoute == TargetRoute::Layer)     ? AnatomyColors::peach :
                                                                     AnatomyColors::accentFull;

    struct KnobDef { juce::String id; juce::String label; };
    std::vector<KnobDef> knobDefs;

    switch (fxType)
    {
    case 0: // Saturation (NextGenKick2完全移植: 10種Typeコンボ + Drive, OutTrim, PreHPF, Dry/Wet)
        {
            satTypeLabel.setText("TYPE", juce::dontSendNotification);
            satTypeLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
            satTypeLabel.setColour(juce::Label::textColourId, accent.withAlpha(0.9f));
            satTypeLabel.setJustificationType(juce::Justification::centred);
            addAndMakeVisible(satTypeLabel);

            satTypeCombo.clear();
            juce::StringArray types{ "Soft Tanh", "Hard Clip", "Triode", "Tape", "Transformer",
                                     "JFET", "BJT", "Wavefold", "Exciter", "Cubic" };
            satTypeCombo.addItemList(types, 1);
            satTypeCombo.setColour(juce::ComboBox::backgroundColourId, AnatomyColors::knobTrack);
            satTypeCombo.setColour(juce::ComboBox::textColourId, AnatomyColors::text);
            satTypeCombo.setColour(juce::ComboBox::outlineColourId, accent.withAlpha(0.6f));
            addAndMakeVisible(satTypeCombo);

            if (proc.apvts.getParameter(pre + "SatType") != nullptr)
            {
                satTypeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                    proc.apvts, pre + "SatType", satTypeCombo);
            }

            knobDefs = {
                { pre + "SatDrive", "DRIVE" },
                { pre + "SatTrim",  "OUT TRIM" },
                { pre + "SatPre",   "PRE HPF" },
                { pre + "SatMix",   "DRY/WET" }
            };
        }
        break;
    case 1: // BitCrusher
        knobDefs = {
            { pre + "BcBits",   "BITS" },
            { pre + "BcDown",   "DOWNSAMPLE" },
            { pre + "BcJitter", "JITTER" },
            { pre + "BcMix",    "DRY/WET" }
        };
        break;
    case 2: // Noise
        {
            juce::StringArray typeNames{ "WHITE", "PINK", "BROWN", "BLUE" };
            for (int i = 0; i < 4; ++i)
            {
                auto btn = std::make_unique<juce::TextButton>(typeNames[i]);
                btn->setClickingTogglesState(true);
                btn->setRadioGroupId(400);
                btn->setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
                btn->setColour(juce::TextButton::buttonOnColourId, accent);
                btn->setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
                btn->setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(accent));
                btn->onClick = [this, i, pre] {
                    if (auto* p = proc.apvts.getParameter(pre + "NsType"))
                        p->setValueNotifyingHost(p->convertTo0to1((float)i));
                };
                addAndMakeVisible(*btn);
                noiseTypeButtons.push_back(std::move(btn));
            }

            if (auto* pVal = proc.apvts.getRawParameterValue(pre + "NsType"))
            {
                int curType = (int)pVal->load();
                if (curType >= 0 && curType < 4)
                    noiseTypeButtons[(size_t)curType]->setToggleState(true, juce::dontSendNotification);
            }

            knobDefs = {
                { pre + "NsDecay",  "DECAY ms" },
                { pre + "NsGain",   "GAIN dB" },
                { pre + "NsAttack", "ATTACK ms" },
                { pre + "NsBpFreq", "BP FREQ" },
                { pre + "NsMix",    "DRY/WET" }
            };
        }
        break;
    case 3: // OTT (OTTx2 Dual Cascade)
        {
            // GLOBAL コントロール: PHASE MODE, XO LINK, STAGE 1 / STAGE 2 切り替え
            ottPhaseModeLabel.setText("PHASE", juce::dontSendNotification);
            ottPhaseModeLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
            ottPhaseModeLabel.setColour(juce::Label::textColourId, accent.withAlpha(0.9f));
            ottPhaseModeLabel.setJustificationType(juce::Justification::centred);
            addAndMakeVisible(ottPhaseModeLabel);

            ottPhaseModeCombo.clear();
            ottPhaseModeCombo.addItem("Color", 1);
            ottPhaseModeCombo.addItem("Align", 2);
            ottPhaseModeCombo.setColour(juce::ComboBox::backgroundColourId, AnatomyColors::knobTrack);
            ottPhaseModeCombo.setColour(juce::ComboBox::textColourId, AnatomyColors::text);
            ottPhaseModeCombo.setColour(juce::ComboBox::outlineColourId, accent.withAlpha(0.6f));
            addAndMakeVisible(ottPhaseModeCombo);

            if (proc.apvts.getParameter(pre + "OttPhaseMode") != nullptr)
            {
                ottPhaseModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                    proc.apvts, pre + "OttPhaseMode", ottPhaseModeCombo);
            }

            ottXoverLinkBtn.setButtonText("XO LINK");
            ottXoverLinkBtn.setClickingTogglesState(true);
            ottXoverLinkBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            ottXoverLinkBtn.setColour(juce::TextButton::buttonOnColourId, accent);
            ottXoverLinkBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
            ottXoverLinkBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(accent));
            addAndMakeVisible(ottXoverLinkBtn);

            if (proc.apvts.getParameter(pre + "OttXoverLink") != nullptr)
            {
                ottXoverLinkAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    proc.apvts, pre + "OttXoverLink", ottXoverLinkBtn);
            }

            for (int i = 0; i < 2; ++i)
            {
                addAndMakeVisible(ottStageBtns[i]);
                ottStageBtns[i].setToggleState(selectedOttStage == i, juce::dontSendNotification);
            }

            addAndMakeVisible(ottBandsBtn);
            ottBandsBtn.setToggleState(showOttBands, juce::dontSendNotification);

            if (selectedOttStage == 0) // STAGE 1
            {
                if (!showOttBands)
                {
                    knobDefs = {
                        { pre + "OttTime",          "S1 TIME" },
                        { pre + "OttLowMidXOver",   "S1 LO/MI" },
                        { pre + "OttMidHighXOver",  "S1 MI/HI" },
                        { pre + "OttGateFloor",     "GATE dB" },
                        { pre + "OttDepth",         "S1 MIX" }
                    };
                }
                else
                {
                    for (auto& b : ottBandSelectBtns) addAndMakeVisible(b);
                    juce::StringArray bns{ "Low", "Mid", "High" };
                    auto bn = bns[selectedOttBand];

                    knobDefs = {
                        { pre + "Ott" + bn + "Up",   "S1 UP" },
                        { pre + "Ott" + bn + "Down", "S1 DOWN" },
                        { pre + "Ott" + bn + "Gain", "S1 GAIN" },
                        { pre + "OttGateFloor",      "GATE dB" },
                        { pre + "OttDepth",          "S1 MIX" }
                    };
                }
            }
            else // STAGE 2
            {
                if (!showOttBands)
                {
                    knobDefs = {
                        { pre + "Ott2Time",          "S2 TIME" },
                        { pre + "Ott2LowMidXOver",   "S2 LO/MI" },
                        { pre + "Ott2MidHighXOver",  "S2 MI/HI" },
                        { pre + "OttGateFloor",      "GATE dB" },
                        { pre + "Ott2Depth",         "S2 MIX" }
                    };
                }
                else
                {
                    for (auto& b : ottBandSelectBtns) addAndMakeVisible(b);
                    juce::StringArray bns{ "Low", "Mid", "High" };
                    auto bn = bns[selectedOttBand];

                    knobDefs = {
                        { pre + "Ott2" + bn + "Up",   "S2 UP" },
                        { pre + "Ott2" + bn + "Down", "S2 DOWN" },
                        { pre + "Ott2" + bn + "Gain", "S2 GAIN" },
                        { pre + "OttGateFloor",       "GATE dB" },
                        { pre + "Ott2Depth",          "S2 MIX" }
                    };
                }
            }
        }
        break;
    case 4: // Glue
        knobDefs = {
            { pre + "GlueThr",   "THR dBFS" },
            { pre + "GlueRatio", "RATIO" },
            { pre + "GlueAtk",   "ATTACK ms" },
            { pre + "GlueRel",   "RELEASE ms" },
            { pre + "GlueMkp",   "MAKEUP dB" },
            { pre + "GlueDepth", "DRY/WET" }
        };
        break;
    case 5: // Limiter (Limit / Clip モード切替 + Ceiling + Dry/Wet)
        {
            limModeLabel.setText("MODE", juce::dontSendNotification);
            limModeLabel.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
            limModeLabel.setColour(juce::Label::textColourId, accent.withAlpha(0.9f));
            limModeLabel.setJustificationType(juce::Justification::centred);
            addAndMakeVisible(limModeLabel);

            limModeCombo.clear();
            limModeCombo.addItem("Limit", 1);
            limModeCombo.addItem("Clip", 2);
            limModeCombo.setColour(juce::ComboBox::backgroundColourId, AnatomyColors::knobTrack);
            limModeCombo.setColour(juce::ComboBox::textColourId, AnatomyColors::text);
            limModeCombo.setColour(juce::ComboBox::outlineColourId, accent.withAlpha(0.6f));
            addAndMakeVisible(limModeCombo);

            if (proc.apvts.getParameter(pre + "LimMode") != nullptr)
            {
                limModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                    proc.apvts, pre + "LimMode", limModeCombo);
            }

            knobDefs = {
                { pre + "LimGain", "IN GAIN dB" },
                { pre + "LimCeil", "CEILING dB" },
                { pre + "LimMix",  "DRY/WET" }
            };
        }
        break;
    case 6: // Transient Shaper (NextGenKick2完全移植)
        knobDefs = {
            { pre + "TsAttack",  "ATTACK" },
            { pre + "TsSustain", "SUSTAIN" },
            { pre + "TsMix",     "DRY/WET" }
        };
        break;
    case 7: // AP_Filter (Kilohearts Disperser 型 ×1/×2/×4 オールパスフィルター)
        {
            auto styleModeBtn = [accent](juce::TextButton& b, juce::Colour onCol) {
                b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
                b.setColour(juce::TextButton::buttonOnColourId, onCol);
                b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
                b.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(onCol));
            };
            styleModeBtn(apX2Btn, AnatomyColors::peach);
            styleModeBtn(apX4Btn, AnatomyColors::rose);
            apX2Btn.setTooltip("x2 Cascade Mode (up to 64 stages; click again to return to x1)");
            apX4Btn.setTooltip("x4 Cascade Mode (up to 128 stages; click again to return to x1)");
            addAndMakeVisible(apX2Btn);
            addAndMakeVisible(apX4Btn);

            if (auto* modeParam = proc.apvts.getParameter(pre + "ApMode"))
                apModeAttachment = std::make_unique<MultiplierButtonAttachment>(*modeParam, apX2Btn, apX4Btn);

            apClipBtn.setClickingTogglesState(true);
            apClipBtn.setTooltip("Safety Clipper (0 dBFS protection against +8 dB phase-dispersion peaks)");
            apClipBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            apClipBtn.setColour(juce::TextButton::buttonOnColourId, accent);
            apClipBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
            apClipBtn.setColour(juce::TextButton::textColourOnId, AnatomyColors::contrastTextFor(accent));
            addAndMakeVisible(apClipBtn);

            if (proc.apvts.getParameter(pre + "ApClip") != nullptr)
                apClipAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                    proc.apvts, pre + "ApClip", apClipBtn);

            addAndMakeVisible(apGroupDelayView);

            knobDefs = {
                { pre + "ApFreq",   "FREQ Hz" },
                { pre + "ApAmount", "AMOUNT" },
                { pre + "ApPinch",  "PINCH Q" },
                { pre + "ApGain",   "OUT dB" },
                { pre + "ApMix",    "DRY/WET" }
            };
        }
        break;
    }

    if (fxType >= 0 && fxType <= 6)
        addAndMakeVisible(fxMeterDisplay);

    for (const auto& def : knobDefs)
    {
        auto knob = std::make_unique<ValueKnob>();
        knob->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        knob->setTextBoxStyle(juce::Slider::TextBoxBelow, false, 56, 13);
        knob->setColour(juce::Slider::rotarySliderFillColourId, accent);
        knob->setColour(juce::Slider::textBoxTextColourId, AnatomyColors::text);
        knob->setPopupDisplayEnabled(true, true, this);
        knob->bindDefaultFromParameter(proc.apvts.getParameter(def.id));
        addAndMakeVisible(*knob);

        detailAttachments.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            proc.apvts, def.id, *knob));
        detailKnobs.push_back(std::move(knob));

        auto label = std::make_unique<juce::Label>();
        label->setText(def.label, juce::dontSendNotification);
        label->setJustificationType(juce::Justification::centred);
        label->setFont(AnatomyColors::monoFont(8.8f, true));
        label->setColour(juce::Label::textColourId, accent.withAlpha(0.92f));
        addAndMakeVisible(*label);
        detailKnobLabels.push_back(std::move(label));
    }

    layoutDetails();
    synchronizeDetailsFromParameters();
    repaint();
}

void FxRackView::layoutDetails()
{
    int fxType = getSlotEffectType(selectedSlot);
    if (fxType < 0 || fxType >= AnatomyAudioProcessor::kNumEffects) return;

    int x = 20;
    int y = kDetailY + 20;

    // Saturation Type コンボボックス
    if (fxType == 0)
    {
        satTypeLabel.setBounds(x, y, 108, 14);
        satTypeCombo.setBounds(x, y + 26, 108, 24);
        x += 120;
    }

    // Limiter Mode コンボボックス
    if (fxType == 5)
    {
        limModeLabel.setBounds(x, y, 84, 14);
        limModeCombo.setBounds(x, y + 26, 84, 24);
        x += 96;
    }

    // Noise Type ボタン (見切れ解消: 2x2 グリッド配置)
    if (fxType == 2 && noiseTypeButtons.size() >= 4)
    {
        constexpr int bw = 58;
        constexpr int bh = 22;
        constexpr int gx = 4;
        constexpr int gy = 6;
        for (int i = 0; i < 4; ++i)
        {
            const int col = i % 2;
            const int row = i / 2;
            noiseTypeButtons[(size_t)i]->setBounds(x + col * (bw + gx), y + 12 + row * (bh + gy), bw, bh);
        }
        x += bw * 2 + gx + 12;
    }

    // OTT コントロール配置 (STAGE 1/2, PHASE MODE, XO LINK, BANDS + L/M/H)
    if (fxType == 3)
    {
        ottStageBtns[0].setBounds(x, y + 6, 66, 22);
        ottStageBtns[1].setBounds(x, y + 32, 66, 22);
        x += 72;

        ottPhaseModeLabel.setBounds(x, y, 76, 14);
        ottPhaseModeCombo.setBounds(x, y + 15, 76, 21);
        ottXoverLinkBtn.setBounds(x, y + 40, 76, 20);
        x += 82;

        ottBandsBtn.setBounds(x, y + 6, 102, 22);
        if (showOttBands)
        {
            for (int i = 0; i < 3; ++i)
                ottBandSelectBtns[i].setBounds(x + i * 35, y + 32, 32, 22);
        }
        x += 108;
    }

    // AP_Filter 左側コントロール配置 (×2 / ×4 排他ボタン, SAFETY CLIP)
    if (fxType == 7)
    {
        apX2Btn.setBounds(x, y + 6, 46, 24);
        apX4Btn.setBounds(x + 50, y + 6, 46, 24);
        apClipBtn.setBounds(x, y + 38, 96, 22);
        x += 108;
    }

    // ノブ配置
    const int knobStep = (fxType == 3) ? 70 : ((fxType == 7) ? 72 : 76);
    const int availKnobH = juce::jlimit(48, 58, getHeight() - (y + 15) - 10);
    for (size_t i = 0; i < detailKnobs.size(); ++i)
    {
        detailKnobLabels[i]->setBounds(x, y, 68, 14);
        detailKnobs[i]->setBounds(x + (68 - availKnobH) / 2, y + 15, availKnobH, availKnobH);
        x += knobStep;
    }

    // 右側: 統一計器ビジュアライザ (全 FX 共通の高さ追従・見切れ防止)
    const int graphX = x + 10;
    const int graphW = getWidth() - 20 - graphX;
    const int graphH = std::max(58, getHeight() - (y - 1) - 10);

    if (fxType == 7)
    {
        apGroupDelayView.setBounds(graphX, y - 1, std::max(140, graphW), graphH);
    }
    else if (fxType >= 0 && fxType <= 6)
    {
        if (graphW >= 120)
        {
            const int cappedW = std::min(360, graphW);
            const int alignedX = getWidth() - 20 - cappedW;
            fxMeterDisplay.setVisible(true);
            fxMeterDisplay.setBounds(alignedX, y - 1, cappedW, graphH);
        }
        else
        {
            fxMeterDisplay.setVisible(false);
        }
    }
}

void FxRackView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    const juce::Colour accent = (activeRoute == TargetRoute::Transient) ? AnatomyColors::accentTransient :
                                (activeRoute == TargetRoute::Tonal)     ? AnatomyColors::accentTonal :
                                (activeRoute == TargetRoute::Layer)     ? AnatomyColors::peach :
                                                                          AnatomyColors::accentFull;

    // 全体シャーシパネル
    AnatomyDraw::drawChassisPanel(g, bounds, accent, false, 6.0f);

    // 上部ヘッダー部アンダーライン
    g.setColour(AnatomyColors::panelLine);
    g.fillRect(10, kHeaderH + 4, getWidth() - 20, 1);

    // ガイドテキスト (等幅)
    g.setFont(AnatomyColors::monoFont(8.8f, false));
    g.setColour(AnatomyColors::textDim.withAlpha(0.75f));
    g.drawText("MODULAR SIGNAL BUS  //  S01 -> S06  (DRAG HEADERS TO REORDER)",
               436, 6, std::max(100, getWidth() - 456), 20, juce::Justification::centredRight, true);

    // 通電シグナルバス描画 (スロット間の結線ライン + 方向シェブロンノード)
    const int availW = getWidth() - 40;
    const int cardGap = 14;
    const int cardW = (availW - (kNumSlots - 1) * cardGap) / kNumSlots;
    const float busY = static_cast<float>(kCardY + kCardH / 2);

    // 最初〜最後のアクティブスロット範囲を求めて通電区間を強調
    int lastActiveSlot = -1;
    for (int s = 0; s < kNumSlots; ++s)
        if (getSlotEffectType(s) >= 0)
            lastActiveSlot = s;

    for (int i = 0; i < kNumSlots - 1; ++i)
    {
        const float x0 = static_cast<float>(20 + (i + 1) * cardW + i * cardGap);
        const float x1 = x0 + static_cast<float>(cardGap);
        const float cx = (x0 + x1) * 0.5f;
        const bool energized = (lastActiveSlot > i);

        // 水平結線ライン
        if (energized)
        {
            g.setColour(accent.withAlpha(0.28f));
            g.drawLine(x0, busY, x1, busY, 4.0f);
            g.setColour(accent.withAlpha(0.90f));
            g.drawLine(x0, busY, x1, busY, 1.5f);
        }
        else
        {
            g.setColour(AnatomyColors::panelLine);
            g.drawLine(x0, busY, x1, busY, 1.0f);
        }

        // 中央方向シェブロン
        juce::Path arrow;
        arrow.startNewSubPath(cx - 2.2f, busY - 3.6f);
        arrow.lineTo(cx + 2.4f, busY);
        arrow.lineTo(cx - 2.2f, busY + 3.6f);
        g.setColour(energized ? AnatomyColors::emphasisColour(accent, 0.22f) : AnatomyColors::textDim.withAlpha(0.45f));
        g.strokePath(arrow, juce::PathStrokeType(1.4f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
    }

    // 詳細エリア (リセスド編集ベイ背景)
    const juce::Rectangle<float> detailBay(14.0f, static_cast<float>(kDetailY - 2),
                                           static_cast<float>(getWidth() - 28),
                                           static_cast<float>(getHeight() - kDetailY - 6));
    g.setColour(AnatomyColors::scopeBg.withAlpha(0.42f));
    g.fillRoundedRectangle(detailBay, 5.0f);
    g.setColour(AnatomyColors::panelLine.withAlpha(0.75f));
    g.drawRoundedRectangle(detailBay, 5.0f, 0.8f);

    // 詳細エリアヘッダー
    g.setColour(accent);
    g.setFont(AnatomyColors::monoFont(9.8f, true));

    const juce::StringArray typeNames{ "SATURATION", "BITCRUSHER", "NOISE GENERATOR", "OTT MULTIBAND", "GLUE COMPRESSOR", "LIMITER", "TRANSIENT SHAPER", "AP_Filter" };
    int t = getSlotEffectType(selectedSlot);
    juce::String fxName = (t >= 0 && t < AnatomyAudioProcessor::kNumEffects) ? typeNames[t] : "BYPASS / EMPTY";

    g.drawText("INSPECTOR  //  S0" + juce::String(selectedSlot + 1) + "  [" + fxName + "]",
               22, kDetailY, 560, 16, juce::Justification::centredLeft);

    g.setColour(accent.withAlpha(0.35f));
    g.fillRect(22, kDetailY + 18, getWidth() - 44, 1);

    if (t < 0 || t >= AnatomyAudioProcessor::kNumEffects)
    {
        g.setColour(AnatomyColors::textDim.withAlpha(0.60f));
        g.setFont(AnatomyColors::monoFont(10.0f, false));
        g.drawText("SELECT AN EFFECT MODULE ON SLOT S0" + juce::String(selectedSlot + 1) + " TO EDIT PARAMETERS",
                   22, kDetailY + 38, getWidth() - 44, 20, juce::Justification::centredLeft);
    }
}

void FxRackView::resized()
{
    int tabW = 98, tabH = 21, gap = 5;
    btnTabTransient.setBounds(20, 5, tabW, tabH);
    btnTabTonal.setBounds(20 + tabW + gap, 5, tabW, tabH);
    btnTabLayer.setBounds(20 + (tabW + gap) * 2, 5, tabW, tabH);
    btnTabFullMix.setBounds(20 + (tabW + gap) * 3, 5, tabW, tabH);

    int availW = getWidth() - 40;
    int cardGap = 14;
    int cardW = (availW - (kNumSlots - 1) * cardGap) / kNumSlots;

    for (int i = 0; i < kNumSlots; ++i)
        cards[(size_t)i]->setBounds(20 + i * (cardW + cardGap), kCardY, cardW, kCardH);

    layoutDetails();
}

void FxRackView::syncFromProcessorLayout()
{
    for (int r = 0; r < 4; ++r)
    {
        TargetRoute rt = (r == 0) ? TargetRoute::Transient :
                         (r == 1) ? TargetRoute::Tonal :
                         (r == 2) ? TargetRoute::FullMix : TargetRoute::Layer;
        laneSlotTypes[(size_t)r] = proc.getLaneSlotLayout(rt);
    }
    updateAllCardStates();
    rebuildDetails();
    repaint();
}

void FxRackView::resetAllSlotsToDefault()
{
    proc.applyDefaultLimiterOnly();
    syncFromProcessorLayout();
    selectedSlot = (activeRoute == TargetRoute::FullMix) ? 5 : 0;
    for (int i = 0; i < kNumSlots; ++i)
        cards[(size_t)i]->setSelected(i == selectedSlot);
    rebuildDetails();
    repaint();
}
