// ==========================================
// File: PluginEditor.cpp
// ANATOMY Precision Acoustic Lab Edition
// ==========================================
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BuildVersion.h"
#include "DSP/AudioFileLoader.h"
#include <cmath>
#include <algorithm>

namespace
{
    constexpr int kBaseW    = 1080;
    constexpr int kBaseH    = 800;
    constexpr int kHeaderH  = 56;
    constexpr int kSepBarH  = 70;
    constexpr int kFullMixH = 138;
    constexpr int kLanesH   = 236;
    constexpr int kFxH      = 268;
    constexpr int kMargin   = 14;

    inline float linearToMeterNorm(float lin) noexcept
    {
        if (lin <= 1.0e-5f) return 0.0f;
        const float db = 20.0f * std::log10(lin);
        // -48 dBFS .. +3 dBFS -> 0.0 .. 1.0
        return juce::jlimit(0.0f, 1.0f, (db + 48.0f) / 51.0f);
    }
}

AnatomyAudioProcessorEditor::AnatomyAudioProcessorEditor(AnatomyAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      separationBar(p),
      fullMixLane(p),
      transientLane(p),
      tonalLane(p),
      layerLane(p),
      fxRackView(p),
      sampleBrowser(p),
      expandedWaveform(p)
{
    formatManager.registerBasicFormats();
    setLookAndFeel(&arcLookAndFeel);

    // --- 1段目: ヘッダーボタン + Preset & A/B バー ---
    audioProcessor.initABSnapshotsIfNeeded();

    prevPresetBtn.setTooltip("Previous saved preset");
    prevPresetBtn.onClick = [this] { navigatePreset(false); };
    nextPresetBtn.setTooltip("Next saved preset");
    nextPresetBtn.onClick = [this] { navigatePreset(true); };

    presetBtn.setTooltip("Browse / Load / Delete / Manage plugin presets (.anat)");
    presetBtn.onClick = [this] { openPresetMenu(); };

    savePresetBtn.setTooltip("Save current state as a preset (Lightweight Ref or Portable Embed Audio)");
    savePresetBtn.onClick = [this] { openSavePresetDialog(); };

    abBtnA.setTooltip("Switch to snapshot A (right-click to copy A <-> B)");
    abBtnA.onClick = [this] {
        audioProcessor.switchABSlot(0);
        fxRackView.syncFromProcessorLayout();
        updateSoloButtonStates();
        updatePresetBarState();
        repaint();
    };
    abBtnB.setTooltip("Switch to snapshot B (right-click to copy A <-> B)");
    abBtnB.onClick = [this] {
        audioProcessor.switchABSlot(1);
        fxRackView.syncFromProcessorLayout();
        updateSoloButtonStates();
        updatePresetBarState();
        repaint();
    };

    class ABContextMouseListener final : public juce::MouseListener
    {
    public:
        ABContextMouseListener(std::function<void(int)> cb, int slot) : callback(std::move(cb)), slotIdx(slot) {}
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (e.mods.isRightButtonDown() && callback) callback(slotIdx);
        }
        std::function<void(int)> callback;
        int slotIdx = 0;
    };
    abMouseListenerA = std::make_unique<ABContextMouseListener>([this](int s) { showABContextMenu(s); }, 0);
    abMouseListenerB = std::make_unique<ABContextMouseListener>([this](int s) { showABContextMenu(s); }, 1);
    abBtnA.addMouseListener(abMouseListenerA.get(), false);
    abBtnB.addMouseListener(abMouseListenerB.get(), false);

    addAndMakeVisible(prevPresetBtn);
    addAndMakeVisible(presetBtn);
    addAndMakeVisible(nextPresetBtn);
    addAndMakeVisible(savePresetBtn);
    addAndMakeVisible(abBtnA);
    addAndMakeVisible(abBtnB);

    applyHeaderButtonTheme();
    updatePresetBarState();

    initButton.setTooltip("Clear all lanes and initialize plugin state");
    initButton.onClick = [this]
    {
        confirmThen("Initialize All Lanes",
                    juce::String::fromUTF8("すべてのレーンの音源を空にして初期状態に戻しますか？"),
                    [this] { initializeAllLanes(); });
    };

    loadButton.setTooltip("Open Smart Sample Browser for FullMix source");
    loadButton.onClick = [this] { sampleBrowser.openForLane(0); };

    prevLoadBtn.onClick = [this] { navigateFullMixSample(false); };
    nextLoadBtn.onClick = [this] { navigateFullMixSample(true); };

    resetButton.setTooltip("Reset all parameters and FX rack to default");
    resetButton.onClick = [this]
    {
        confirmThen("Reset Parameters",
                    juce::String::fromUTF8("すべてのパラメータをデフォルトに戻しますか？"),
                    [this] { resetAllParameters(); });
    };

    scaleButton.setTooltip("Cycle UI window size (100% / 120% / 135%) or drag bottom-right corner");
    scaleButton.onClick = [this] { cycleWindowScale(); };

    addAndMakeVisible(initButton);
    addAndMakeVisible(loadButton);
    addAndMakeVisible(prevLoadBtn);
    addAndMakeVisible(nextLoadBtn);
    addAndMakeVisible(resetButton);
    addAndMakeVisible(scaleButton);

    // テーマ選択 (Index 0 = Lab Carbon + 既存10テーマ)
    themeCombo.addItemList(AnatomyColors::getThemeNames(), 1);
    themeCombo.setSelectedId(1, juce::dontSendNotification);
    themeCombo.setTooltip("Switch instrument color theme");
    themeCombo.onChange = [this]
    {
        int idx = themeCombo.getSelectedId() - 1;
        AnatomyColors::setTheme(idx);
        lastThemeIndex = idx;
        arcLookAndFeel.syncThemeColours();
        applyHeaderButtonTheme();
        separationBar.updateThemeColors();
        fullMixLane.updateThemeColors();
        transientLane.updateThemeColors();
        tonalLane.updateThemeColors();
        layerLane.updateThemeColors();
        fxRackView.updateThemeColors();
        sampleBrowser.updateThemeColors();
        expandedWaveform.updateThemeColors();
        repaint();
        for (auto* child : getChildren()) child->repaint();
    };
    addAndMakeVisible(themeCombo);

    // --- 1.5段目: Separation Engine Bar ---
    addAndMakeVisible(separationBar);

    // --- 2段目: FullMix & Layer (50% スプリット) ---
    fullMixLane.setSelected(true);
    fullMixLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::FullMix) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::FullMix);
            safeThis->fullMixLane.setSelected(true);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    fullMixLane.onBeforeChanged = [this] { repaint(); };
    fullMixLane.onExpandRequested = [this] { openExpandedWaveform(0); };
    fullMixLane.onFileDropped = [this](const juce::File& file) { loadAudioFile(file); };
    addAndMakeVisible(fullMixLane);

    layerLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Layer) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Layer);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(true);
            safeThis->repaint();
        });
    };
    layerLane.onExpandRequested = [this] { openExpandedWaveform(3); };
    layerLane.onSampleChanged = [this] { audioProcessor.offlineMixRenderer.triggerRender(); repaint(); };
    layerLane.onSoloChanged = [this] { updateSoloButtonStates(); };
    layerLane.onBrowseRequested = [this] { sampleBrowser.openForLane(3); };
    layerLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(layerLane);

    // --- 3段目: TransientView & TonalView ---
    transientLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Transient) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Transient);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(true);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    transientLane.onExpandRequested = [this] { openExpandedWaveform(1); };
    transientLane.onSampleChanged = [this] { audioProcessor.offlineMixRenderer.triggerRender(); repaint(); };
    transientLane.onSoloChanged = [this] { updateSoloButtonStates(); };
    transientLane.onBrowseRequested = [this] { sampleBrowser.openForLane(1); };
    transientLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(transientLane);

    tonalLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Tonal) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Tonal);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(true);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    tonalLane.onExpandRequested = [this] { openExpandedWaveform(2); };
    tonalLane.onSampleChanged = [this] { audioProcessor.offlineMixRenderer.triggerRender(); repaint(); };
    tonalLane.onSoloChanged = [this] { updateSoloButtonStates(); };
    tonalLane.onBrowseRequested = [this] { sampleBrowser.openForLane(2); };
    tonalLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(tonalLane);

    // --- 4段目: Card FX Rack ---
    fxRackView.onRouteTabChanged = [this](TargetRoute route) {
        fullMixLane.setSelected(route == TargetRoute::FullMix);
        transientLane.setSelected(route == TargetRoute::Transient);
        tonalLane.setSelected(route == TargetRoute::Tonal);
        layerLane.setSelected(route == TargetRoute::Layer);
        repaint();
    };
    addAndMakeVisible(fxRackView);

    // --- 独自スマートサンプルブラウザ (オーバーレイ) ---
    sampleBrowser.onSampleChosen = [this](int laneIndex, const juce::File& file) {
        if (laneIndex == 0)      loadAudioFile(file);
        else if (laneIndex == 1) transientLane.loadSampleFile(file);
        else if (laneIndex == 2) tonalLane.loadSampleFile(file);
        else if (laneIndex == 3) layerLane.loadSampleFile(file);
    };
    sampleBrowser.onLibraryUpdated = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addChildComponent(sampleBrowser);

    // --- 拡大波形エディタ・オーバーレイ ---
    expandedWaveform.onSnapChanged = [this](int laneIdx, bool on) {
        if (laneIdx == 0)      fullMixLane.setSnapEnabled(on);
        else if (laneIdx == 1) transientLane.setSnapEnabled(on);
        else if (laneIdx == 2) tonalLane.setSnapEnabled(on);
        else if (laneIdx == 3) layerLane.setSnapEnabled(on);
    };
    addChildComponent(expandedWaveform);

    updateSoloButtonStates();
    lastFxLayoutRevision = audioProcessor.getFxLayoutRevision();

    lastSeenSeparationGen = audioProcessor.getSeparationGeneration();
    juce::AudioBuffer<float> initFull, initTrans, initTonal, initLayer;
    std::vector<float> initRatios;
    if (audioProcessor.offlineMixRenderer.getRenderedResults(initFull, initTrans, initTonal, initLayer, initRatios, true))
    {
        if (fullMixLane.isBeforeActive())
        {
            cachedLaneBuffers[0].makeCopyOf(audioProcessor.getRawInputBufferForUI());
            cachedFullMixRatios.clear();
            fullMixLane.setWaveBuffer(cachedLaneBuffers[0]);
        }
        else
        {
            cachedLaneBuffers[0].makeCopyOf(initFull);
            cachedFullMixRatios = initRatios;
            fullMixLane.setWaveBuffer(initFull);
            fullMixLane.setWaveRatioData(initRatios);
        }
        cachedLaneBuffers[1].makeCopyOf(initTrans);
        cachedLaneBuffers[2].makeCopyOf(initTonal);
        cachedLaneBuffers[3].makeCopyOf(initLayer);
        transientLane.setWaveBuffer(initTrans, true);
        tonalLane.setWaveBuffer(initTonal);
        layerLane.setWaveBuffer(initLayer);
    }

    audioProcessor.offlineMixRenderer.triggerRender();

    tooltipWindow = std::make_unique<juce::TooltipWindow>(this, 420);

    // 6A: リサイズ対応 + 下限・上限クランプ
    setResizable(true, true);
    setResizeLimits(1000, 740, 1680, 1240);
    setSize(kBaseW, kBaseH);
    startTimerHz(30);
}

AnatomyAudioProcessorEditor::~AnatomyAudioProcessorEditor()
{
    stopTimer();
    abBtnA.removeMouseListener(abMouseListenerA.get());
    abBtnB.removeMouseListener(abMouseListenerB.get());
    abMouseListenerA.reset();
    abMouseListenerB.reset();
    tooltipWindow.reset();
    removeAllChildren();
    setLookAndFeel(nullptr);
}

void AnatomyAudioProcessorEditor::applyHeaderButtonTheme()
{
    auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        b.setColour(juce::TextButton::textColourOffId, c);
    };

    styleBtn(presetBtn,     AnatomyColors::text);
    styleBtn(savePresetBtn, AnatomyColors::accentFull);
    styleBtn(initButton,    AnatomyColors::rose);
    styleBtn(loadButton,    AnatomyColors::accentTransient);
    styleBtn(resetButton,   AnatomyColors::textDim);
    styleBtn(scaleButton,   AnatomyColors::accentFull);

    themeCombo.setColour(juce::ComboBox::backgroundColourId, AnatomyColors::knobTrack);
    themeCombo.setColour(juce::ComboBox::textColourId, AnatomyColors::text);
    themeCombo.setColour(juce::ComboBox::outlineColourId, AnatomyColors::panelLine);

    updatePresetBarState();
}

void AnatomyAudioProcessorEditor::updatePresetBarState()
{
    const auto pf = audioProcessor.getCurrentPresetFile();
    if (pf.existsAsFile())
    {
        const bool embedded = PresetManager::isPresetEmbedded(pf);
        presetBtn.setButtonText((embedded ? "* " : "") + pf.getFileNameWithoutExtension());
        presetBtn.setTooltip(pf.getFileNameWithoutExtension()
                             + (embedded ? " [Portable / Embedded Audio]" : " [Lightweight / File Path Ref]"));
    }
    else
    {
        presetBtn.setButtonText("PRESET");
        presetBtn.setTooltip("Browse / Load / Delete / Manage plugin presets (.anat)");
    }

    const int active = audioProcessor.getActiveABSlot();
    auto styleAB = [](juce::TextButton& b, bool isOn) {
        if (isOn)
        {
            const juce::Colour bg = AnatomyColors::accentFull;
            b.setColour(juce::TextButton::buttonColourId, bg);
            b.setColour(juce::TextButton::textColourOffId, AnatomyColors::contrastTextFor(bg));
        }
        else
        {
            b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
            b.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
        }
    };
    styleAB(abBtnA, active == 0);
    styleAB(abBtnB, active == 1);
}

void AnatomyAudioProcessorEditor::showABContextMenu(int clickedSlot)
{
    juce::PopupMenu menu;
    menu.addItem(1, "Copy A -> B");
    menu.addItem(2, "Copy B -> A");
    menu.addSeparator();
    menu.addItem(3, clickedSlot == 0 ? "Switch to A" : "Switch to B");

    auto* target = (clickedSlot == 0) ? &abBtnA : &abBtnB;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(target),
        [this, clickedSlot](int res) {
            if (res == 1)      audioProcessor.copyABSlot(0, 1);
            else if (res == 2) audioProcessor.copyABSlot(1, 0);
            else if (res == 3)
            {
                audioProcessor.switchABSlot(clickedSlot);
                fxRackView.syncFromProcessorLayout();
                updateSoloButtonStates();
            }
            updatePresetBarState();
            repaint();
        });
}

void AnatomyAudioProcessorEditor::openPresetMenu()
{
    auto files = PresetManager::listPresetFiles();
    const auto cur = audioProcessor.getCurrentPresetFile();

    juce::PopupMenu menu;
    menu.addSectionHeader("USER PRESETS (.anat)");
    if (files.empty())
    {
        menu.addItem(9000, "(No presets saved yet)", false);
    }
    else
    {
        for (int i = 0; i < static_cast<int>(files.size()); ++i)
        {
            const auto& f = files[static_cast<size_t>(i)];
            const bool isCurrent = (f == cur);
            const bool emb = PresetManager::isPresetEmbedded(f);
            juce::String label = f.getFileNameWithoutExtension() + (emb ? "  [EMB]" : "  [REF]");
            menu.addItem(1 + i, label, true, isCurrent);
        }
    }

    menu.addSeparator();
    menu.addItem(8001, "Save Preset...");
    menu.addItem(8002, "Save As Portable (Embed Audio)...");
    if (cur.existsAsFile())
        menu.addItem(8003, "Delete \"" + cur.getFileNameWithoutExtension() + "\"");
    menu.addItem(8004, "Open Presets Folder");
    menu.addItem(8005, "Export Preset File...");
    menu.addItem(8006, "Import Preset File...");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&presetBtn),
        [this, files](int res) {
            if (res <= 0) return;
            if (res >= 1 && res <= static_cast<int>(files.size()))
            {
                loadPresetFileWithRefresh(files[static_cast<size_t>(res - 1)]);
                return;
            }
            if (res == 8001) { openSavePresetDialog(); return; }
            if (res == 8002)
            {
                auto* aw = new juce::AlertWindow("Save Portable Preset",
                    "Saves parameters, FX layout, and embedded audio buffers inside the preset.",
                    juce::MessageBoxIconType::NoIcon, this);
                auto defName = audioProcessor.getCurrentPresetFile().existsAsFile()
                             ? audioProcessor.getCurrentPresetFile().getFileNameWithoutExtension()
                             : juce::String("My Anatomy Patch");
                aw->addTextEditor("name", defName, "Preset Name:");
                aw->addButton("Save Portable", 1, juce::KeyPress(juce::KeyPress::returnKey));
                aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
                juce::Component::SafePointer<juce::AlertWindow> safeAw(aw);
                aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, safeAw](int r) {
                    if (r == 1 && safeThis != nullptr && safeAw != nullptr)
                    {
                        auto nm = safeAw->getTextEditorContents("name").trim();
                        if (nm.isNotEmpty())
                        {
                            auto outFile = PresetManager::makePresetFile(nm);
                            safeThis->audioProcessor.savePresetToFile(outFile, true);
                            safeThis->updatePresetBarState();
                        }
                    }
                }), true);
                return;
            }
            if (res == 8003)
            {
                auto targetFile = audioProcessor.getCurrentPresetFile();
                if (targetFile.existsAsFile())
                {
                    confirmThen("Delete Preset",
                        juce::String::fromUTF8("プリセット「") + targetFile.getFileNameWithoutExtension() + juce::String::fromUTF8("」を削除しますか？"),
                        [this, targetFile] {
                            targetFile.moveToTrash();
                            audioProcessor.setCurrentPresetFile({});
                            updatePresetBarState();
                        });
                }
                return;
            }
            if (res == 8004)
            {
                PresetManager::getPresetsDirectory().revealToUser();
                return;
            }
            if (res == 8005)
            {
                fileChooser = std::make_unique<juce::FileChooser>(
                    "Export ANATOMY Preset (.anat)",
                    PresetManager::getPresetsDirectory().getChildFile("MyPreset.anat"),
                    "*.anat");
                fileChooser->launchAsync(
                    juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                    [this](const juce::FileChooser& fc) {
                        auto f = fc.getResult();
                        if (f != juce::File())
                        {
                            if (!f.hasFileExtension(".anat")) f = f.withFileExtension(".anat");
                            audioProcessor.savePresetToFile(f, true);
                            updatePresetBarState();
                        }
                    });
                return;
            }
            if (res == 8006)
            {
                fileChooser = std::make_unique<juce::FileChooser>(
                    "Import ANATOMY Preset (.anat)",
                    PresetManager::getPresetsDirectory(),
                    "*.anat");
                fileChooser->launchAsync(
                    juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [this](const juce::FileChooser& fc) {
                        auto f = fc.getResult();
                        if (f.existsAsFile())
                            loadPresetFileWithRefresh(f);
                    });
                return;
            }
        });
}

void AnatomyAudioProcessorEditor::openSavePresetDialog()
{
    auto* aw = new juce::AlertWindow("Save Preset",
        "Lightweight (default) stores settings + file path references.\nCheck Embed Audio for a portable self-contained preset.",
        juce::MessageBoxIconType::NoIcon, this);

    const auto cur = audioProcessor.getCurrentPresetFile();
    const juce::String defName = cur.existsAsFile()
                               ? cur.getFileNameWithoutExtension()
                               : (audioProcessor.getLastLoadedFile(0).existsAsFile()
                                  ? audioProcessor.getLastLoadedFile(0).getFileNameWithoutExtension()
                                  : juce::String("Untitled"));

    aw->addTextEditor("name", defName, "Preset Name:");
    aw->addComboBox("mode", { "Lightweight (Path Reference)", "Portable (Embed Audio)" }, "Save Mode:");
    aw->getComboBoxComponent("mode")->setSelectedItemIndex(0, juce::dontSendNotification);
    aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));

    juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
    juce::Component::SafePointer<juce::AlertWindow> safeAw(aw);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, safeAw](int r) {
        if (r == 1 && safeThis != nullptr && safeAw != nullptr)
        {
            const auto name = safeAw->getTextEditorContents("name").trim();
            const bool embed = (safeAw->getComboBoxComponent("mode")->getSelectedItemIndex() == 1);
            if (name.isNotEmpty())
            {
                const auto target = PresetManager::makePresetFile(name);
                if (safeThis->audioProcessor.savePresetToFile(target, embed))
                    safeThis->updatePresetBarState();
            }
        }
    }), true);
}

void AnatomyAudioProcessorEditor::loadPresetFileWithRefresh(const juce::File& file)
{
    if (!audioProcessor.loadPresetFromFile(file, formatManager))
        return;

    lastFxLayoutRevision = audioProcessor.getFxLayoutRevision();
    fxRackView.syncFromProcessorLayout();
    updateSoloButtonStates();
    transientLane.refreshCustomSampleLabel();
    tonalLane.refreshCustomSampleLabel();
    layerLane.refreshCustomSampleLabel();
    transientLane.requestAutoFit();
    separationBar.syncFromProcessor(true);
    updatePresetBarState();
    wasProcessing = audioProcessor.isCurrentlyProcessing();
    repaint();
}

void AnatomyAudioProcessorEditor::navigatePreset(bool isNext)
{
    const auto nextFile = PresetManager::getNeighborPreset(audioProcessor.getCurrentPresetFile(), isNext);
    if (nextFile.existsAsFile())
        loadPresetFileWithRefresh(nextFile);
}

void AnatomyAudioProcessorEditor::cycleWindowScale()
{
    scalePresetIndex = (scalePresetIndex + 1) % 3;
    static constexpr float kScales[3] = { 1.0f, 1.20f, 1.35f };
    static const char* kLabels[3]     = { "100%", "120%", "135%" };

    const float s = kScales[scalePresetIndex];
    scaleButton.setButtonText(kLabels[scalePresetIndex]);
    setSize(static_cast<int>(std::round(kBaseW * s)),
            static_cast<int>(std::round(kBaseH * s)));
}

void AnatomyAudioProcessorEditor::updateSoloButtonStates()
{
    transientLane.updateSoloState();
    tonalLane.updateSoloState();
    layerLane.updateSoloState();
}

void AnatomyAudioProcessorEditor::resetAllParameters()
{
    audioProcessor.clearCustomSampleFromUI(1);
    audioProcessor.clearCustomSampleFromUI(2);
    audioProcessor.clearCustomSampleFromUI(3);

    for (auto* param : audioProcessor.getParameters())
        param->setValueNotifyingHost(param->getDefaultValue());

    fxRackView.resetAllSlotsToDefault();

    for (int l = 1; l <= 3; ++l)
        audioProcessor.setLaneLocked(l, false);
    audioProcessor.setCurrentPresetFile({});
    audioProcessor.setSoloMode(0);
    updateSoloButtonStates();
    updatePresetBarState();

    transientLane.resetCustomSampleState();
    tonalLane.resetCustomSampleState();
    layerLane.resetCustomSampleState();
    transientLane.requestAutoFit();

    double sr = audioProcessor.getFileSampleRate();
    float durMs = (sr > 0.0) ? (static_cast<float>(audioProcessor.getRawInputBufferForUI().getNumSamples()) / static_cast<float>(sr)) * 1000.0f : 0.0f;
    audioProcessor.setOffsetsFromUI(0, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(1, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(2, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(3, 0.0f, durMs);
    audioProcessor.setFadeFromUI(0, 0.0f, 0.0f, 0.0f, 0.0f);
    audioProcessor.setFadeFromUI(1, 0.0f, 0.0f, 0.0f, 0.0f);
    audioProcessor.setFadeFromUI(2, 0.0f, 0.0f, 0.0f, 0.0f);
    audioProcessor.setFadeFromUI(3, 0.0f, 0.0f, 0.0f, 0.0f);

    audioProcessor.offlineMixRenderer.triggerRender();
    repaint();
}

void AnatomyAudioProcessorEditor::initializeAllLanes()
{
    for (auto* param : audioProcessor.getParameters())
        param->setValueNotifyingHost(param->getDefaultValue());

    fxRackView.resetAllSlotsToDefault();
    for (int l = 1; l <= 3; ++l)
        audioProcessor.setLaneLocked(l, false);
    audioProcessor.setCurrentPresetFile({});
    audioProcessor.setSoloMode(0);
    updateSoloButtonStates();
    updatePresetBarState();
    fullMixLane.resetBeforeState();

    audioProcessor.clearAllSamples();
    lastSeenSeparationGen = audioProcessor.getSeparationGeneration();
    wasProcessing = false;

    transientLane.resetCustomSampleState();
    tonalLane.resetCustomSampleState();
    layerLane.resetCustomSampleState();

    juce::AudioBuffer<float> emptyBuf;
    std::vector<float> emptyRatios;
    for (int i = 0; i < 4; ++i) cachedLaneBuffers[i].setSize(0, 0);
    cachedFullMixRatios.clear();
    expandedWaveform.closeOverlay();
    fullMixLane.setWaveRatioData(emptyRatios);
    fullMixLane.setWaveBuffer(emptyBuf);
    transientLane.setWaveBuffer(emptyBuf, true);
    tonalLane.setWaveBuffer(emptyBuf);
    layerLane.setWaveBuffer(emptyBuf);

    fullMixLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    transientLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    tonalLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    layerLane.setWaveOffsets(0.0f, 0.0f, 44100.0);

    fullMixLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);
    transientLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);
    tonalLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);
    layerLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);

    separationBar.syncFromProcessor(true);
    repaint();
}

void AnatomyAudioProcessorEditor::confirmThen(const juce::String& title, const juce::String& message, std::function<void()> action)
{
    juce::AlertWindow::showOkCancelBox(
        juce::MessageBoxIconType::QuestionIcon, title, message, "Yes", "No", this,
        juce::ModalCallbackFunction::create([action](int result)
        {
            if (result == 1 && action != nullptr) action();
        }));
}

bool AnatomyAudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray&)
{
    return true;
}

void AnatomyAudioProcessorEditor::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (audioProcessor.isCurrentlyProcessing() || files.size() == 0) return;

    juce::File file(files[0]);
    auto ext = file.getFileExtension().toLowerCase();
    if (ext != ".wav" && ext != ".aif" && ext != ".aiff" && ext != ".mp3" && ext != ".flac") return;

    juce::Point<int> dropPoint(x, y);
    if (fullMixLane.getBounds().contains(dropPoint))
        loadAudioFile(file);
}

void AnatomyAudioProcessorEditor::timerCallback()
{
    audioProcessor.handleAsyncReanalysis();
    audioProcessor.flushPendingExports();

    const uint64_t curRev = audioProcessor.getFxLayoutRevision();
    if (curRev != lastFxLayoutRevision)
    {
        lastFxLayoutRevision = curRev;
        fxRackView.syncFromProcessorLayout();
        updateSoloButtonStates();
        transientLane.refreshCustomSampleLabel();
        tonalLane.refreshCustomSampleLabel();
        layerLane.refreshCustomSampleLabel();
        updatePresetBarState();
    }

    separationBar.syncFromProcessor();
    fxRackView.synchronizeDetailsFromParameters();

    // 6B: ロックフリー読み取り専用テレメトリ取得 (ピーク & 4レーン再生位置)
    float expandedPlayheadMs = -1.0f;
    {
        const auto tel = audioProcessor.consumeLiveTelemetry();

        const float normL = linearToMeterNorm(tel.peakL);
        const float normR = linearToMeterNorm(tel.peakR);

        // 高速アタック・滑らか減衰 (30Hz 換算 ~18 dB/s)
        meterDispL = (normL >= meterDispL) ? normL : std::max(0.0f, meterDispL - 0.045f);
        meterDispR = (normR >= meterDispR) ? normR : std::max(0.0f, meterDispR - 0.045f);

        if (normL >= meterHoldL) { meterHoldL = normL; meterHoldFramesL = 32; }
        else if (meterHoldFramesL > 0) --meterHoldFramesL;
        else meterHoldL = std::max(meterDispL, meterHoldL - 0.025f);

        if (normR >= meterHoldR) { meterHoldR = normR; meterHoldFramesR = 32; }
        else if (meterHoldFramesR > 0) --meterHoldFramesR;
        else meterHoldR = std::max(meterDispR, meterHoldR - 0.025f);

        if (tel.peakL >= 0.995f || tel.peakR >= 0.995f)
            clipLatchFrames = 45;
        else if (clipLatchFrames > 0)
            --clipLatchFrames;

        fullMixLane.setPlayheadMs(tel.playheadMs[0]);
        transientLane.setPlayheadMs(tel.playheadMs[1]);
        tonalLane.setPlayheadMs(tel.playheadMs[2]);
        layerLane.setPlayheadMs(tel.playheadMs[3]);
        expandedPlayheadMs = (expandedWaveform.isOpen())
            ? tel.playheadMs[juce::jlimit(0, 3, expandedWaveform.getActiveLaneIndex())]
            : -1.0f;
    }

    // 波形バッファ更新
    juce::AudioBuffer<float> tempTrans, tempTonal, tempFullMix, tempLayer;
    std::vector<float> mixRatios;
    bool waveBufferUpdated = false;
    if (audioProcessor.offlineMixRenderer.getRenderedResults(tempFullMix, tempTrans, tempTonal, tempLayer, mixRatios))
    {
        waveBufferUpdated = true;
        const uint64_t curGen = audioProcessor.getSeparationGeneration();
        const bool sepUpdated = (curGen != lastSeenSeparationGen);
        if (sepUpdated) lastSeenSeparationGen = curGen;

        if (fullMixLane.isBeforeActive())
        {
            cachedLaneBuffers[0].makeCopyOf(audioProcessor.getRawInputBufferForUI());
            cachedFullMixRatios.clear();
            fullMixLane.setWaveBuffer(cachedLaneBuffers[0]);
        }
        else
        {
            cachedLaneBuffers[0].makeCopyOf(tempFullMix);
            cachedFullMixRatios = mixRatios;
            fullMixLane.setWaveBuffer(tempFullMix);
            fullMixLane.setWaveRatioData(mixRatios);
        }

        cachedLaneBuffers[1].makeCopyOf(tempTrans);
        cachedLaneBuffers[2].makeCopyOf(tempTonal);
        cachedLaneBuffers[3].makeCopyOf(tempLayer);
        transientLane.setWaveBuffer(tempTrans, sepUpdated);
        tonalLane.setWaveBuffer(tempTonal);
        layerLane.setWaveBuffer(tempLayer);
    }

    double sr = audioProcessor.getFileSampleRate();
    if (sr <= 0.0) sr = 44100.0;

    fullMixLane.setWaveOffsets(audioProcessor.fullMixStartOffsetMs, audioProcessor.fullMixEndOffsetMs, sr);
    transientLane.setWaveOffsets(audioProcessor.transStartOffsetMs, audioProcessor.transEndOffsetMs, sr);
    tonalLane.setWaveOffsets(audioProcessor.tonalStartOffsetMs, audioProcessor.tonalEndOffsetMs, sr);
    layerLane.setWaveOffsets(audioProcessor.layerStartOffsetMs, audioProcessor.layerEndOffsetMs, sr);

    float fmInMs, fmOutMs, fmInTension, fmOutTension;
    audioProcessor.getFadeForUI(0, fmInMs, fmOutMs, fmInTension, fmOutTension);
    fullMixLane.setWaveFade(fmInMs, fmOutMs, fmInTension, fmOutTension);

    float tInMs, tOutMs, tInTension, tOutTension;
    audioProcessor.getFadeForUI(1, tInMs, tOutMs, tInTension, tOutTension);
    transientLane.setWaveFade(tInMs, tOutMs, tInTension, tOutTension);

    float oInMs, oOutMs, oInTension, oOutTension;
    audioProcessor.getFadeForUI(2, oInMs, oOutMs, oInTension, oOutTension);
    tonalLane.setWaveFade(oInMs, oOutMs, oInTension, oOutTension);

    float lInMs, lOutMs, lInTension, lOutTension;
    audioProcessor.getFadeForUI(3, lInMs, lOutMs, lInTension, lOutTension);
    layerLane.setWaveFade(lInMs, lOutMs, lInTension, lOutTension);

    // 拡大波形オーバーレイが開いている場合は最新状態とプレイヘッドをリアルタイム同期
    if (expandedWaveform.isOpen())
    {
        const int el = expandedWaveform.getActiveLaneIndex();
        float sMs = 0.0f, eMs = 0.0f, fi = 0.0f, fo = 0.0f, fit = 0.0f, fot = 0.0f;
        if (el == 0)
        {
            sMs = audioProcessor.fullMixStartOffsetMs; eMs = audioProcessor.fullMixEndOffsetMs;
            fi = fmInMs; fo = fmOutMs; fit = fmInTension; fot = fmOutTension;
        }
        else if (el == 1)
        {
            sMs = audioProcessor.transStartOffsetMs; eMs = audioProcessor.transEndOffsetMs;
            fi = tInMs; fo = tOutMs; fit = tInTension; fot = tOutTension;
        }
        else if (el == 2)
        {
            sMs = audioProcessor.tonalStartOffsetMs; eMs = audioProcessor.tonalEndOffsetMs;
            fi = oInMs; fo = oOutMs; fit = oInTension; fot = oOutTension;
        }
        else
        {
            sMs = audioProcessor.layerStartOffsetMs; eMs = audioProcessor.layerEndOffsetMs;
            fi = lInMs; fo = lOutMs; fit = lInTension; fot = lOutTension;
        }
        expandedWaveform.syncFromLiveState(
            waveBufferUpdated ? &cachedLaneBuffers[el] : nullptr,
            (waveBufferUpdated && el == 0) ? &cachedFullMixRatios : nullptr,
            sMs, eMs, sr, fi, fo, fit, fot,
            expandedPlayheadMs,
            getLaneDisplaySampleName(el));
    }

    auto& rawBuf = audioProcessor.getRawInputBufferForUI();
    if (rawBuf.getNumSamples() > 0)
    {
        double lengthSec = static_cast<double>(rawBuf.getNumSamples()) / sr;
        hudLength = juce::String(lengthSec, 2) + "s";
        hudSr     = juce::String(sr * 0.001, (static_cast<int>(sr) % 1000 == 0) ? 0 : 1) + "kHz";
    }
    else
    {
        hudLength = "---";
        hudSr     = "44.1kHz";
    }

    if (audioProcessor.isCurrentlyProcessing())
    {
        int percent = static_cast<int>(std::round(audioProcessor.getHpssProgress() * 100.0f));
        hudStatus = "SPLICING " + juce::String(percent) + "%";
    }
    else if (audioProcessor.isPitchBaking())
    {
        hudStatus = "BAKING PITCH";
    }
    else
    {
        hudStatus = "READY";
    }

    if (wasProcessing && !audioProcessor.isCurrentlyProcessing())
    {
        wasProcessing = false;
        updateSoloButtonStates();
        repaint();
    }

    repaint(0, 0, getWidth(), kHeaderH);
}

void AnatomyAudioProcessorEditor::drawStereoLedMeter(juce::Graphics& g, juce::Rectangle<float> bounds) const
{
    AnatomyDraw::drawRecessedWell(g, bounds, 4.0f);
    g.setColour(AnatomyColors::panelLine);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 0.8f);

    const float padX = 14.0f;
    const float rightPad = 12.0f;
    const float trackX = bounds.getX() + padX;
    const float trackW = std::max(24.0f, bounds.getWidth() - padX - rightPad);

    auto drawChannel = [&](float y, const char* chLabel, float level, float hold)
    {
        g.setFont(AnatomyColors::monoFont(7.8f, true));
        g.setColour(AnatomyColors::textDim);
        g.drawText(chLabel, static_cast<int>(bounds.getX()) + 4, static_cast<int>(y) - 2, 10, 10,
                   juce::Justification::centredLeft, false);

        constexpr int kSegs = 16;
        const float segGap = 1.5f;
        const float segW = (trackW - segGap * (kSegs - 1)) / static_cast<float>(kSegs);
        const float segH = 6.0f;

        for (int i = 0; i < kSegs; ++i)
        {
            const float thresh = static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const float sx = trackX + static_cast<float>(i) * (segW + segGap);
            const bool lit = (level >= thresh - (0.5f / kSegs));

            juce::Colour segCol = (i >= 14) ? AnatomyColors::rose
                                : (i >= 11) ? AnatomyColors::peach
                                            : AnatomyColors::accentTransient;

            g.setColour(lit ? segCol.withAlpha(0.92f) : AnatomyColors::knobTrack.withAlpha(0.42f));
            g.fillRoundedRectangle(sx, y, segW, segH, 1.0f);
        }

        // ピークホールドティック
        if (hold > 0.02f)
        {
            const float hx = trackX + juce::jlimit(0.0f, 1.0f, hold) * trackW;
            g.setColour(hold >= 0.92f ? AnatomyColors::rose : AnatomyColors::text);
            g.fillRect(hx - 0.75f, y - 0.5f, 1.5f, segH + 1.0f);
        }
    };

    const float topY = bounds.getY() + 7.5f;
    const float btmY = bounds.getY() + 18.5f;
    drawChannel(topY, "L", meterDispL, meterHoldL);
    drawChannel(btmY, "R", meterDispR, meterHoldR);

    // 右端 CLIP インジケータ LED
    const float clipX = bounds.getRight() - 8.0f;
    const float clipY = bounds.getCentreY() - 3.0f;
    if (clipLatchFrames > 0)
    {
        g.setColour(AnatomyColors::rose.withAlpha(0.45f));
        g.fillEllipse(clipX - 2.0f, clipY - 2.0f, 10.0f, 10.0f);
        g.setColour(AnatomyColors::rose);
    }
    else
    {
        g.setColour(AnatomyColors::knobTrack.withAlpha(0.65f));
    }
    g.fillEllipse(clipX, clipY, 5.5f, 5.5f);
}

void AnatomyAudioProcessorEditor::paint(juce::Graphics& g)
{
    // 全体カーボンシャーシ背景
    g.fillAll(AnatomyColors::bg);

    // ヘッダーバー背景 & 下端ディバイダー
    {
        juce::ColourGradient hdrGrad(AnatomyColors::panel.brighter(0.05f), 0.0f, 0.0f,
                                     AnatomyColors::bg, 0.0f, static_cast<float>(kHeaderH), false);
        g.setGradientFill(hdrGrad);
        g.fillRect(0, 0, getWidth(), kHeaderH);

        g.setColour(AnatomyColors::panelLine);
        g.fillRect(0, kHeaderH - 1, getWidth(), 1);
    }

    // --- 左端: 幾何学スプリットエンブレム + ロゴ ---
    {
        const float ex = 16.0f;
        const float ey = 12.0f;
        const float ew = 26.0f;
        const float eh = 28.0f;
        const juce::Rectangle<float> emblem(ex, ey, ew, eh);
        AnatomyDraw::drawRecessedWell(g, emblem, 4.0f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(emblem, 4.0f, 0.9f);

        // 左側: シャープトランジェントパルス (シアン)
        juce::Path pTr;
        pTr.startNewSubPath(ex + 3.5f, ey + 15.0f);
        pTr.lineTo(ex + 7.0f, ey + 15.0f);
        pTr.lineTo(ex + 9.5f, ey + 5.5f);
        pTr.lineTo(ex + 12.0f, ey + 23.0f);
        pTr.lineTo(ex + 13.8f, ey + 15.0f);
        g.setColour(AnatomyColors::accentTransient);
        g.strokePath(pTr, juce::PathStrokeType(1.5f));

        // 右側: 滑らかトーナル波 (マゼンタ)
        juce::Path pTo;
        pTo.startNewSubPath(ex + 14.5f, ey + 15.0f);
        pTo.cubicTo(ex + 16.5f, ey + 8.5f, ex + 19.0f, ey + 21.5f, ex + 22.5f, ey + 15.0f);
        g.setColour(AnatomyColors::accentTonal);
        g.strokePath(pTo, juce::PathStrokeType(1.4f));

        // タイトルロゴ
        g.setFont(AnatomyColors::uiFont(19.0f, true));
        juce::ColourGradient titleGrad(AnatomyColors::text, 48.0f, 10.0f,
                                       AnatomyColors::accentTransient.interpolatedWith(AnatomyColors::text, 0.45f), 192.0f, 28.0f, false);
        g.setGradientFill(titleGrad);
        g.drawText("A N A T O M Y", 48, 8, 156, 22, juce::Justification::centredLeft);

        g.setFont(AnatomyColors::monoFont(7.8f, false));
        g.setColour(AnatomyColors::textDim);
        g.drawText("OTODESK // SPLICE LAB V" ANATOMY_VERSION_STRING, 49, 32, 160, 13, juce::Justification::centredLeft);
    }

    // --- Preset & A/B バー背景フレーム ---
    if (!headerPresetFrameRect.isEmpty())
    {
        const auto pf = headerPresetFrameRect.toFloat();
        AnatomyDraw::drawRecessedWell(g, pf, 4.0f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(pf.reduced(0.5f), 4.0f, 0.8f);
    }

    // --- 中央: OLED テレメトリディスプレイ ---
    if (headerOledRect.getWidth() > 110)
    {
        const auto oledF = headerOledRect.toFloat();
        AnatomyDraw::drawRecessedWell(g, oledF, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(oledF.reduced(0.5f), 4.5f, 0.85f);

        // 上段: ステータス LED + SR / LEN / STATE
        const bool isBusy = audioProcessor.isCurrentlyProcessing();
        const bool isBake = audioProcessor.isPitchBaking();
        const juce::Colour stateCol = isBusy ? AnatomyColors::peach
                                    : (isBake ? AnatomyColors::babyBlue : AnatomyColors::accentTransient);

        const float ledX = oledF.getX() + 9.0f;
        const float ledY = oledF.getY() + 10.0f;
        g.setColour(stateCol.withAlpha(0.35f));
        g.fillEllipse(ledX - 4.0f, ledY - 4.0f, 8.0f, 8.0f);
        g.setColour(stateCol);
        g.fillEllipse(ledX - 2.0f, ledY - 2.0f, 4.0f, 4.0f);

        const int stateW = (headerOledRect.getWidth() < 185) ? 56 : 74;
        g.setFont(AnatomyColors::monoFont(8.4f, true));
        g.setColour(stateCol);
        g.drawText(hudStatus, static_cast<int>(ledX) + 6, headerOledRect.getY() + 3, stateW, 14,
                   juce::Justification::centredLeft, true);

        const juce::String rightTele = (headerOledRect.getWidth() >= 225)
                                     ? ("SR " + hudSr + "  LEN " + hudLength)
                                     : ((headerOledRect.getWidth() >= 180)
                                        ? (hudSr + " " + hudLength)
                                        : ("LEN " + hudLength));
        g.setFont(AnatomyColors::monoFont(8.2f, false));
        g.setColour(AnatomyColors::text.withAlpha(0.84f));
        g.drawText(rightTele,
                   headerOledRect.getX() + 16 + stateW, headerOledRect.getY() + 3,
                   std::max(36, headerOledRect.getWidth() - (22 + stateW)), 14,
                   juce::Justification::centredRight, true);

        // 微細水平仕切り
        g.setColour(AnatomyColors::grid);
        g.fillRect(headerOledRect.getX() + 6, headerOledRect.getY() + 18, headerOledRect.getWidth() - 12, 1);

        // 下段: 選択レーンバッジ + サンプル名
        TargetRoute route = fxRackView.getTargetRoute();
        juce::String selectedLaneName;
        juce::String selectedSampleName;
        juce::Colour selectedColour = AnatomyColors::textDim;

        if (route == TargetRoute::Transient)
        {
            selectedLaneName = "TRN";
            selectedColour = AnatomyColors::accentTransient;
            if (audioProcessor.isCustomSampleLoaded(1))
            {
                auto f = audioProcessor.getLastLoadedFile(1);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(1);
            }
            else if (auto f = audioProcessor.getLastLoadedFile(0); f.existsAsFile())
                selectedSampleName = f.getFileName();
        }
        else if (route == TargetRoute::Tonal)
        {
            selectedLaneName = "TON";
            selectedColour = AnatomyColors::accentTonal;
            if (audioProcessor.isCustomSampleLoaded(2))
            {
                auto f = audioProcessor.getLastLoadedFile(2);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(2);
            }
            else if (auto f = audioProcessor.getLastLoadedFile(0); f.existsAsFile())
                selectedSampleName = f.getFileName();
        }
        else if (route == TargetRoute::Layer)
        {
            selectedLaneName = "LYR";
            selectedColour = AnatomyColors::peach;
            if (audioProcessor.isCustomSampleLoaded(3))
            {
                auto f = audioProcessor.getLastLoadedFile(3);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(3);
            }
            else
                selectedSampleName = "(No Sample)";
        }
        else
        {
            selectedLaneName = "MIX";
            selectedColour = AnatomyColors::accentFull;
            if (auto f = audioProcessor.getLastLoadedFile(0); f.existsAsFile())
                selectedSampleName = f.getFileName();
        }

        if (selectedSampleName.isEmpty())
            selectedSampleName = "(No Sample Loaded)";

        const juce::Rectangle<float> tagRect(oledF.getX() + 6.0f, oledF.getY() + 21.0f, 34.0f, 13.0f);
        g.setColour(selectedColour.withAlpha(0.22f));
        g.fillRoundedRectangle(tagRect, 2.5f);
        g.setColour(selectedColour.withAlpha(0.85f));
        g.drawRoundedRectangle(tagRect, 2.5f, 0.8f);
        g.setFont(AnatomyColors::monoFont(8.0f, true));
        g.drawText(selectedLaneName, tagRect.toNearestInt(), juce::Justification::centred, false);

        g.setFont(AnatomyColors::monoFont(9.0f, false));
        g.setColour(AnatomyColors::text.withAlpha(0.92f));
        g.drawText(selectedSampleName,
                   static_cast<int>(tagRect.getRight()) + 6, headerOledRect.getY() + 20,
                   std::max(40, headerOledRect.getWidth() - 52), 15,
                   juce::Justification::centredLeft, true);
    }

    // --- リアルタイム極小ステレオ L/R LED ピークメーター (6B) ---
    if (headerMeterRect.getWidth() >= 70)
        drawStereoLedMeter(g, headerMeterRect.toFloat());

    // --- 解析中オーバーレイ表示 ---
    if (audioProcessor.isCurrentlyProcessing())
    {
        g.setColour(juce::Colours::black.withAlpha(AnatomyColors::isLight ? 0.44f : 0.68f));
        g.fillRect(0, kHeaderH, getWidth(), getHeight() - kHeaderH);

        float progress = audioProcessor.getHpssProgress();
        int percent = static_cast<int>(std::round(progress * 100.0f));

        const juce::Rectangle<float> box(getWidth() * 0.5f - 170.0f, getHeight() * 0.5f - 44.0f, 340.0f, 88.0f);
        AnatomyDraw::drawChassisPanel(g, box, AnatomyColors::accentTransient, true, 6.0f);

        g.setFont(AnatomyColors::monoFont(12.5f, true));
        g.setColour(AnatomyColors::accentTransient);
        g.drawText("SPLICING SOURCE ATOMS  //  " + juce::String(percent) + "%",
                   box.toNearestInt().withHeight(34).translated(0, 10), juce::Justification::centred);

        const juce::Rectangle<float> barTrack(box.getX() + 28.0f, box.getCentreY() + 10.0f, box.getWidth() - 56.0f, 8.0f);
        AnatomyDraw::drawRecessedWell(g, barTrack, 4.0f);
        if (progress > 0.005f)
        {
            g.setColour(AnatomyColors::accentTransient);
            g.fillRoundedRectangle(barTrack.withWidth(barTrack.getWidth() * progress), 4.0f);
        }
    }
}

void AnatomyAudioProcessorEditor::resized()
{
    // --- 1段目: ヘッダー右側コントロール ---
    // [INIT 38] [LOAD 44] [◀ 20] [▶ 20] [RST 34] [100% 40] [THEME 90]
    int hX = getWidth() - kMargin;
    const int btnY = 16;
    const int btnH = 24;

    hX -= 90; themeCombo.setBounds(hX, btnY, 90, btnH);
    hX -= (4 + 40); scaleButton.setBounds(hX, btnY, 40, btnH);
    hX -= (4 + 34); resetButton.setBounds(hX, btnY, 34, btnH);
    hX -= (6 + 20); nextLoadBtn.setBounds(hX, btnY, 20, btnH);
    hX -= (2 + 20); prevLoadBtn.setBounds(hX, btnY, 20, btnH);
    hX -= (3 + 44); loadButton.setBounds(hX, btnY, 44, btnH);
    hX -= (4 + 38); initButton.setBounds(hX, btnY, 38, btnH);

    // --- Preset & A/B バー (ロゴ右側) ---
    const bool compactHdr = (getWidth() < 1040);
    const int presetNameW = compactHdr ? 76 : 96;
    const int saveW       = compactHdr ? 34 : 38;
    const int pX0 = 212;
    int pX = pX0 + 4;
    const int pY = 16;
    const int pH = 24;

    prevPresetBtn.setBounds(pX, pY, 18, pH); pX += 20;
    presetBtn.setBounds(pX, pY, presetNameW, pH); pX += presetNameW + 2;
    nextPresetBtn.setBounds(pX, pY, 18, pH); pX += 22;
    savePresetBtn.setBounds(pX, pY, saveW, pH); pX += saveW + 4;
    abBtnA.setBounds(pX, pY, 21, pH); pX += 22;
    abBtnB.setBounds(pX, pY, 21, pH); pX += 25;
    headerPresetFrameRect = juce::Rectangle<int>(pX0, 9, pX - pX0, 38);

    // メーターと OLED ディスプレイ (残余幅すべて)
    const int meterW = compactHdr ? 84 : 102;
    const int meterRight = hX - 8;
    headerMeterRect = juce::Rectangle<int>(meterRight - meterW, 9, meterW, 38);

    const int oledLeft = headerPresetFrameRect.getRight() + 8;
    const int oledW = std::max(0, headerMeterRect.getX() - 8 - oledLeft);
    headerOledRect = juce::Rectangle<int>(oledLeft, 9, oledW, 38);

    // --- 縦方向リサイズ対応レイアウト (6A) ---
    const int fullW = getWidth() - kMargin * 2;
    const int availH = getHeight() - kHeaderH - 12;
    const int fixedGaps = 6 + 6 + 6;
    const int contentH = std::max(400, availH - kSepBarH - fixedGaps);

    const int baseContentH = kFullMixH + kLanesH + kFxH; // 642
    const int deltaH = contentH - baseContentH;

    const int fullMixH = std::max(118, kFullMixH + static_cast<int>(std::round(deltaH * 0.28f)));
    const int lanesH   = std::max(206, kLanesH   + static_cast<int>(std::round(deltaH * 0.46f)));
    const int fxH      = std::max(246, contentH - fullMixH - lanesH);

    int curY = kHeaderH + 4;
    separationBar.setBounds(kMargin, curY, fullW, kSepBarH);
    curY += kSepBarH + 6;

    const int laneGap = 10;
    const int halfW = (fullW - laneGap) / 2;

    fullMixLane.setBounds(kMargin, curY, halfW, fullMixH);
    layerLane.setBounds(kMargin + halfW + laneGap, curY, fullW - halfW - laneGap, fullMixH);
    curY += fullMixH + 6;

    transientLane.setBounds(kMargin, curY, halfW, lanesH);
    tonalLane.setBounds(kMargin + halfW + laneGap, curY, fullW - halfW - laneGap, lanesH);
    curY += lanesH + 6;

    fxRackView.setBounds(kMargin, curY, fullW, fxH);

    // 最前面スマートブラウザ & 拡大波形オーバーレイ
    sampleBrowser.setBounds(getLocalBounds());
    expandedWaveform.setBounds(getLocalBounds());
}

juce::String AnatomyAudioProcessorEditor::getLaneDisplaySampleName(int laneIndex) const
{
    if (laneIndex == 1)
    {
        if (audioProcessor.isCustomSampleLoaded(1))
        {
            auto f = audioProcessor.getLastLoadedFile(1);
            return f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(1);
        }
        auto f = audioProcessor.getLastLoadedFile(0);
        return f.existsAsFile() ? f.getFileName() : juce::String();
    }
    if (laneIndex == 2)
    {
        if (audioProcessor.isCustomSampleLoaded(2))
        {
            auto f = audioProcessor.getLastLoadedFile(2);
            return f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(2);
        }
        auto f = audioProcessor.getLastLoadedFile(0);
        return f.existsAsFile() ? f.getFileName() : juce::String();
    }
    if (laneIndex == 3)
    {
        if (audioProcessor.isCustomSampleLoaded(3))
        {
            auto f = audioProcessor.getLastLoadedFile(3);
            return f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(3);
        }
        return juce::String();
    }
    auto f = audioProcessor.getLastLoadedFile(0);
    return f.existsAsFile() ? f.getFileName() : juce::String();
}

void AnatomyAudioProcessorEditor::openExpandedWaveform(int laneIndex)
{
    if (audioProcessor.isCurrentlyProcessing() || sampleBrowser.isVisible())
        return;

    const int li = juce::jlimit(0, 3, laneIndex);
    double sr = audioProcessor.getFileSampleRate();
    if (sr <= 0.0) sr = 44100.0;

    float sMs = 0.0f, eMs = 0.0f, fi = 0.0f, fo = 0.0f, fit = 0.0f, fot = 0.0f;
    bool snapOn = true;
    if (li == 0)
    {
        sMs = audioProcessor.fullMixStartOffsetMs;
        eMs = audioProcessor.fullMixEndOffsetMs;
        audioProcessor.getFadeForUI(0, fi, fo, fit, fot);
        snapOn = fullMixLane.isSnapEnabled();
    }
    else if (li == 1)
    {
        sMs = audioProcessor.transStartOffsetMs;
        eMs = audioProcessor.transEndOffsetMs;
        audioProcessor.getFadeForUI(1, fi, fo, fit, fot);
        snapOn = transientLane.isSnapEnabled();
    }
    else if (li == 2)
    {
        sMs = audioProcessor.tonalStartOffsetMs;
        eMs = audioProcessor.tonalEndOffsetMs;
        audioProcessor.getFadeForUI(2, fi, fo, fit, fot);
        snapOn = tonalLane.isSnapEnabled();
    }
    else
    {
        sMs = audioProcessor.layerStartOffsetMs;
        eMs = audioProcessor.layerEndOffsetMs;
        audioProcessor.getFadeForUI(3, fi, fo, fit, fot);
        snapOn = layerLane.isSnapEnabled();
    }

    const std::vector<float> emptyRatios;
    expandedWaveform.openForLane(
        li,
        cachedLaneBuffers[li],
        (li == 0 && !fullMixLane.isBeforeActive()) ? cachedFullMixRatios : emptyRatios,
        sMs, eMs, sr,
        fi, fo, fit, fot,
        snapOn,
        getLaneDisplaySampleName(li));
}

void AnatomyAudioProcessorEditor::loadAudioFile(const juce::File& file)
{
    auto reader = AudioFileLoader::openReader(file, formatManager);
    if (reader == nullptr)
        return;

    const double sr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
    const int maxAllowed = static_cast<int>(sr * 300.0);
    juce::AudioBuffer<float> buffer;
    if (!AudioFileLoader::readBufferSafe(*reader, buffer, maxAllowed, 2))
        return;

    audioProcessor.startSeparation(buffer, sr);
    audioProcessor.setLastLoadedFile(0, file);
    wasProcessing = true;
}

void AnatomyAudioProcessorEditor::navigateFullMixSample(bool isNext)
{
    auto nextFile = audioProcessor.getNeighborAudioFile(0, isNext);
    if (nextFile.existsAsFile())
        loadAudioFile(nextFile);
}
