// ==========================================
// File: SampleBrowserOverlay.cpp
// ANATOMY V1.3.4: 独自スマートサンプルブラウザ実装
// ==========================================
#include "SampleBrowserOverlay.h"
#include <algorithm>

SampleBrowserOverlay::SampleBrowserOverlay(AnatomyAudioProcessor& p)
    : processor(p)
{
    formatManager.registerBasicFormats();
    setWantsKeyboardFocus(true);
    setVisible(false);

    // --- 検索ボックス ---
    searchEditor.setTextToShowWhenEmpty("Search sample or folder...", AnatomyColors::textDim);
    searchEditor.setColour(juce::TextEditor::backgroundColourId, AnatomyColors::panel);
    searchEditor.setColour(juce::TextEditor::textColourId, AnatomyColors::text);
    searchEditor.setColour(juce::TextEditor::outlineColourId, AnatomyColors::panelLine);
    searchEditor.setColour(juce::TextEditor::focusedOutlineColourId, AnatomyColors::accentFull);
    searchEditor.onTextChange = [this] { applyFiltersAndSort(false); };
    searchEditor.onEscapeKey  = [this] { closeBrowser(); };
    addAndMakeVisible(searchEditor);

    clearSearchBtn.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
    clearSearchBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::textDim);
    clearSearchBtn.onClick = [this] {
        searchEditor.clear();
        applyFiltersAndSort(false);
    };
    addAndMakeVisible(clearSearchBtn);

    // --- フォルダ絞込コンボ ---
    folderCombo.onChange = [this] {
        const int id = folderCombo.getSelectedId();
        selectedFolderFilterIdx = (id <= 1) ? -1 : (id - 2);
        applyFiltersAndSort(false);
    };
    addAndMakeVisible(folderCombo);

    // --- ヘッダーアクションボタン ---
    auto styleBtn = [](juce::TextButton& b, juce::Colour c) {
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        b.setColour(juce::TextButton::textColourOffId, c);
    };

    styleBtn(addFolderBtn, AnatomyColors::mint);
    addFolderBtn.setTooltip("Add a sample folder to the shared library");
    addFolderBtn.onClick = [this] {
        auto lastF = processor.getLastLoadedFile(activeLaneIndex);
        juce::File initDir = lastF.existsAsFile() ? lastF.getParentDirectory() : juce::File();
        FolderMenuHelper::launchAddFolderChooser(
            this, fileChooser, processor.getSampleFolderManager(),
            activeLaneIndex, getLaneTitle(), initDir,
            [this] {
                refreshFromLibrary(true);
                if (onLibraryUpdated) onLibraryUpdated();
            });
    };
    addAndMakeVisible(addFolderBtn);

    styleBtn(osFileBtn, AnatomyColors::text);
    osFileBtn.setTooltip("Open standard OS file picker");
    osFileBtn.onClick = [this] { launchOsFileChooser(); };
    addAndMakeVisible(osFileBtn);

    styleBtn(closeBtn, AnatomyColors::rose);
    closeBtn.setTooltip("Close browser (Esc)");
    closeBtn.onClick = [this] { closeBrowser(); };
    addAndMakeVisible(closeBtn);

    // --- タグフィルタバー ---
    tagAllBtn.onClick = [this] {
        activeTagMask = SampleTag::None;
        updateTagButtonStyles();
        applyFiltersAndSort(false);
    };
    addAndMakeVisible(tagAllBtn);

    for (int i = 0; i < SampleTag::kNumTags; ++i)
    {
        const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(i)];
        tagBtns[static_cast<size_t>(i)].setButtonText(SampleTag::getName(bit));
        tagBtns[static_cast<size_t>(i)].setTooltip("Click: Filter by " + juce::String(SampleTag::getName(bit))
                                                   + " (Shift+Click: Multi-select)");
        tagBtns[static_cast<size_t>(i)].onClick = [this, bit] {
            const auto mods = juce::ModifierKeys::getCurrentModifiers();
            if (mods.isShiftDown() || mods.isCommandDown())
            {
                activeTagMask ^= bit;
            }
            else
            {
                activeTagMask = (activeTagMask == bit) ? SampleTag::None : bit;
            }
            updateTagButtonStyles();
            applyFiltersAndSort(false);
        };
        addAndMakeVisible(tagBtns[static_cast<size_t>(i)]);
    }

    // --- ソート切替 ---
    sortCombo.addItem("Sort: Name", 1);
    sortCombo.addItem("Sort: Short -> Long", 2);
    sortCombo.addItem("Sort: Long -> Short", 3);
    sortCombo.addItem("Sort: Dark -> Bright", 4);
    sortCombo.addItem("Sort: Bright -> Dark", 5);
    sortCombo.setSelectedId(1, juce::dontSendNotification);
    sortCombo.onChange = [this] {
        sortMode = std::max(0, sortCombo.getSelectedId() - 1);
        applyFiltersAndSort(true);
    };
    addAndMakeVisible(sortCombo);

    // --- 仮想リスト ---
    listBox.setModel(this);
    listBox.setRowHeight(30);
    listBox.setMultipleSelectionEnabled(false);
    listBox.setColour(juce::ListBox::backgroundColourId, AnatomyColors::scopeBg);
    listBox.setColour(juce::ListBox::outlineColourId, AnatomyColors::panelLine);
    listBox.setOutlineThickness(1);
    addAndMakeVisible(listBox);

    // --- フッター ---
    styleBtn(rescanBtn, AnatomyColors::textDim);
    rescanBtn.setTooltip("Rescan registered folders for new files (Shift+Click: Re-analyze all tags)");
    rescanBtn.onClick = [this] {
        const bool forceTags = juce::ModifierKeys::getCurrentModifiers().isShiftDown();
        processor.getSampleFolderManager().triggerRescanAll(forceTags);
    };
    addAndMakeVisible(rescanBtn);

    styleBtn(playBtn, AnatomyColors::mint);
    playBtn.setTooltip("Audition selected sample");
    playBtn.onClick = [this] { auditionSelectedRow(); };
    addAndMakeVisible(playBtn);

    styleBtn(stopBtn, AnatomyColors::textDim);
    stopBtn.setTooltip("Stop audition playback");
    stopBtn.onClick = [this] {
        processor.getAuditionPlayer().stop();
        repaint();
    };
    addAndMakeVisible(stopBtn);

    autoPlayToggle.setToggleState(true, juce::dontSendNotification);
    autoPlayToggle.setTooltip("Automatically audition sample on click or Up/Down arrow");
    autoPlayToggle.onClick = [this] { autoPlayEnabled = autoPlayToggle.getToggleState(); };
    addAndMakeVisible(autoPlayToggle);

    volSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    volSlider.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    volSlider.setRange(0.0, 1.0, 0.01);
    volSlider.setValue(processor.getAuditionPlayer().getGain(), juce::dontSendNotification);
    volSlider.setTooltip("Audition preview volume");
    volSlider.onValueChange = [this] {
        processor.getAuditionPlayer().setGain(static_cast<float>(volSlider.getValue()));
    };
    addAndMakeVisible(volSlider);

    styleBtn(syncRndBtn, AnatomyColors::accentFull);
    syncRndBtn.setTooltip("Sync current browser tag filter to this lane's RND button");
    syncRndBtn.onClick = [this] {
        auto& mgr = processor.getSampleFolderManager();
        const uint32_t curRnd = mgr.getRandomTagMask(activeLaneIndex);
        if (curRnd == activeTagMask && activeTagMask != SampleTag::None)
            mgr.setRandomTagMask(activeLaneIndex, SampleTag::None);
        else
            mgr.setRandomTagMask(activeLaneIndex, activeTagMask);
        updateSyncRndButtonText();
        if (onLibraryUpdated) onLibraryUpdated();
    };
    addAndMakeVisible(syncRndBtn);

    keepOpenToggle.setToggleState(false, juce::dontSendNotification);
    keepOpenToggle.setTooltip("Keep browser open after loading a sample");
    keepOpenToggle.onClick = [this] { keepOpenOnLoad = keepOpenToggle.getToggleState(); };
    addAndMakeVisible(keepOpenToggle);

    styleBtn(loadBtn, AnatomyColors::mint);
    loadBtn.setTooltip("Load selected sample into lane (Enter / Double-click)");
    loadBtn.onClick = [this] { loadSelectedRow(); };
    addAndMakeVisible(loadBtn);
}

SampleBrowserOverlay::~SampleBrowserOverlay()
{
    stopTimer();
    listBox.setModel(nullptr);
    processor.getAuditionPlayer().stop();
}

juce::Colour SampleBrowserOverlay::getLaneAccent() const noexcept
{
    if (activeLaneIndex == 0) return AnatomyColors::accentFull;
    if (activeLaneIndex == 1) return AnatomyColors::accentTransient;
    if (activeLaneIndex == 2) return AnatomyColors::accentTonal;
    return AnatomyColors::peach;
}

juce::String SampleBrowserOverlay::getLaneTitle() const noexcept
{
    if (activeLaneIndex == 0) return "FULLMIX";
    if (activeLaneIndex == 1) return "TRANSIENT";
    if (activeLaneIndex == 2) return "TONAL";
    return "LAYER";
}

juce::Rectangle<int> SampleBrowserOverlay::getCardBounds() const noexcept
{
    const int cw = std::min(980, getWidth() - 40);
    const int ch = std::min(700, getHeight() - 40);
    return juce::Rectangle<int>((getWidth() - cw) / 2, (getHeight() - ch) / 2, cw, ch);
}

void SampleBrowserOverlay::openForLane(int laneIndex)
{
    activeLaneIndex = juce::jlimit(0, 3, laneIndex);
    selectedFolderFilterIdx = -1;
    searchEditor.clear();
    previewErrorText.clear();
    lastSelectionChangedRow = -1;
    lastSelectionChangedMs = 0;

    // レーンに応じた標準タグを初期選択（FullMix -> ALL, Transient -> TRANSIENT, Tonal -> TONAL, Layer -> ALL）
    if (activeLaneIndex == 1)      activeTagMask = SampleTag::Transient;
    else if (activeLaneIndex == 2) activeTagMask = SampleTag::Tonal;
    else                           activeTagMask = SampleTag::None;

    syncRndBtn.setVisible(activeLaneIndex >= 1);

    updateThemeColors();

    refreshFromLibrary(false);

    // もし初期タグの一致が 0 件だがサンプル自体は存在する場合は ALL を自動表示（迷子防止）
    if (filteredIndices.empty() && !allLaneSamples.empty() && activeTagMask != SampleTag::None)
    {
        activeTagMask = SampleTag::None;
        updateTagButtonStyles();
        applyFiltersAndSort(false);
    }

    updateSyncRndButtonText();
    setVisible(true);
    toFront(true);
    resized();
    grabKeyboardFocus();
    startTimerHz(15);
    repaint();
}

void SampleBrowserOverlay::closeBrowser()
{
    stopTimer();
    processor.getAuditionPlayer().stop();
    lastAuditionedPath.clear();
    previewErrorText.clear();
    setVisible(false);
}

void SampleBrowserOverlay::updateThemeColors()
{
    const juce::Colour accent = getLaneAccent();
    const juce::Colour btnBg = AnatomyColors::knobTrack;

    searchEditor.setTextToShowWhenEmpty("Search sample or folder...", AnatomyColors::textDim);
    searchEditor.setColour(juce::TextEditor::backgroundColourId, AnatomyColors::scopeBg);
    searchEditor.setColour(juce::TextEditor::textColourId, AnatomyColors::text);
    searchEditor.setColour(juce::TextEditor::outlineColourId, AnatomyColors::panelLine);
    searchEditor.setColour(juce::TextEditor::focusedOutlineColourId, accent);
    searchEditor.applyColourToAllText(AnatomyColors::text, true);

    auto styleBtn = [&](juce::TextButton& b, juce::Colour fg) {
        b.setColour(juce::TextButton::buttonColourId, btnBg);
        b.setColour(juce::TextButton::textColourOffId, fg);
    };

    styleBtn(clearSearchBtn, AnatomyColors::textDim);
    styleBtn(addFolderBtn,   AnatomyColors::mint);
    styleBtn(osFileBtn,      AnatomyColors::text);
    styleBtn(closeBtn,       AnatomyColors::rose);
    styleBtn(rescanBtn,      AnatomyColors::textDim);
    styleBtn(playBtn,        accent);
    styleBtn(stopBtn,        AnatomyColors::textDim);
    styleBtn(loadBtn,        accent);

    for (auto* cb : { &folderCombo, &sortCombo })
    {
        cb->setColour(juce::ComboBox::backgroundColourId, AnatomyColors::scopeBg);
        cb->setColour(juce::ComboBox::textColourId, AnatomyColors::text);
        cb->setColour(juce::ComboBox::outlineColourId, AnatomyColors::panelLine);
        cb->setColour(juce::ComboBox::arrowColourId, AnatomyColors::textDim);
    }

    for (auto* tg : { &autoPlayToggle, &keepOpenToggle })
    {
        tg->setColour(juce::ToggleButton::textColourId, AnatomyColors::text);
        tg->setColour(juce::ToggleButton::tickColourId, accent);
        tg->setColour(juce::ToggleButton::tickDisabledColourId, AnatomyColors::textDim);
    }

    volSlider.setColour(juce::Slider::trackColourId, accent);
    volSlider.setColour(juce::Slider::thumbColourId, AnatomyColors::text);
    volSlider.setColour(juce::Slider::backgroundColourId, AnatomyColors::knobTrack);

    listBox.setColour(juce::ListBox::backgroundColourId, AnatomyColors::scopeBg);
    listBox.setColour(juce::ListBox::outlineColourId, AnatomyColors::panelLine);

    updateTagButtonStyles();
    updateSyncRndButtonText();
    listBox.repaint();
    repaint();
}

void SampleBrowserOverlay::timerCallback()
{
    if (!isVisible()) return;

    auto& mgr = processor.getSampleFolderManager();
    const uint64_t rev = mgr.getDataRevision();
    const int analyzed = mgr.getAnalyzedFileCount();
    const bool scanning = mgr.isScanning();

    if (rev != lastSeenRevision)
    {
        refreshFromLibrary(true);
    }
    else if (analyzed != lastSeenAnalyzed || scanning != lastSeenScanning)
    {
        lastSeenAnalyzed = analyzed;
        lastSeenScanning = scanning;
        repaint();
    }

    // 試聴再生中は行の再生インジケータを滑らかに再描画
    if (processor.getAuditionPlayer().isPlaying())
        listBox.repaint();
}

void SampleBrowserOverlay::refreshFromLibrary(bool preserveSelection)
{
    auto& mgr = processor.getSampleFolderManager();
    lastSeenRevision = mgr.getDataRevision();
    lastSeenAnalyzed = mgr.getAnalyzedFileCount();
    lastSeenScanning = mgr.isScanning();

    allLaneSamples = mgr.getSamplesForLane(activeLaneIndex, false);
    updateFolderComboItems();
    applyFiltersAndSort(preserveSelection);
    updateSyncRndButtonText();
    repaint();
}

void SampleBrowserOverlay::updateFolderComboItems()
{
    const auto folders = processor.getSampleFolderManager().getFolders();
    const int prevSel = folderCombo.getSelectedId();

    folderCombo.clear(juce::dontSendNotification);
    folderCombo.addItem("All Active Folders", 1);

    for (int i = 0; i < static_cast<int>(folders.size()); ++i)
    {
        if (!folders[static_cast<size_t>(i)].isEnabledForLane(activeLaneIndex)) continue;
        juce::File dir(folders[static_cast<size_t>(i)].path);
        juce::String label = dir.getFileName();
        if (label.isEmpty()) label = folders[static_cast<size_t>(i)].path;
        folderCombo.addItem(label + " (" + juce::String(folders[static_cast<size_t>(i)].cachedFileCount) + ")", i + 2);
    }

    if (prevSel > 0 && folderCombo.indexOfItemId(prevSel) >= 0)
        folderCombo.setSelectedId(prevSel, juce::dontSendNotification);
    else
    {
        folderCombo.setSelectedId(1, juce::dontSendNotification);
        selectedFolderFilterIdx = -1;
    }
}

void SampleBrowserOverlay::applyFiltersAndSort(bool preserveSelection)
{
    juce::String prevSelectedPath;
    if (preserveSelection)
    {
        const int curRow = listBox.getSelectedRow();
        if (curRow >= 0 && curRow < static_cast<int>(filteredIndices.size()))
            prevSelectedPath = allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(curRow)])].fullPath;
    }

    const juce::String query = searchEditor.getText().trim().toLowerCase();

    tagCounts.fill(0);
    totalCountForCurrentFolder = 0;
    filteredIndices.clear();
    filteredIndices.reserve(allLaneSamples.size());

    for (int i = 0; i < static_cast<int>(allLaneSamples.size()); ++i)
    {
        const auto& s = allLaneSamples[static_cast<size_t>(i)];

        if (selectedFolderFilterIdx >= 0 && s.folderIndex != selectedFolderFilterIdx)
            continue;

        if (query.isNotEmpty())
        {
            const bool matchName   = s.fileName.toLowerCase().contains(query);
            const bool matchFolder = s.folderName.toLowerCase().contains(query);
            if (!matchName && !matchFolder) continue;
        }

        // タグ別の件数をカウント（検索・フォルダ絞込反映済み）
        ++totalCountForCurrentFolder;
        for (int t = 0; t < SampleTag::kNumTags; ++t)
            if ((s.tagMask & SampleTag::kAllBits[static_cast<size_t>(t)]) != 0u)
                ++tagCounts[static_cast<size_t>(t)];

        if (activeTagMask != SampleTag::None && (s.tagMask & activeTagMask) == 0u)
            continue;

        filteredIndices.push_back(i);
    }

    // ソート適用
    if (sortMode == 1) // Short -> Long
    {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allLaneSamples[static_cast<size_t>(a)].durationSec < allLaneSamples[static_cast<size_t>(b)].durationSec;
        });
    }
    else if (sortMode == 2) // Long -> Short
    {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allLaneSamples[static_cast<size_t>(a)].durationSec > allLaneSamples[static_cast<size_t>(b)].durationSec;
        });
    }
    else if (sortMode == 3) // Dark -> Bright
    {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allLaneSamples[static_cast<size_t>(a)].brightness < allLaneSamples[static_cast<size_t>(b)].brightness;
        });
    }
    else if (sortMode == 4) // Bright -> Dark
    {
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allLaneSamples[static_cast<size_t>(a)].brightness > allLaneSamples[static_cast<size_t>(b)].brightness;
        });
    }

    updateTagButtonStyles();
    listBox.updateContent();

    if (prevSelectedPath.isNotEmpty())
    {
        for (int r = 0; r < static_cast<int>(filteredIndices.size()); ++r)
        {
            if (allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(r)])].fullPath == prevSelectedPath)
            {
                listBox.selectRow(r, true, false); // dontSendNotification to avoid re-triggering audition
                break;
            }
        }
    }
    listBox.repaint();
}

void SampleBrowserOverlay::updateTagButtonStyles()
{
    const bool allActive = (activeTagMask == SampleTag::None);
    const bool light = AnatomyColors::isLight;
    tagAllBtn.setButtonText("ALL (" + juce::String(totalCountForCurrentFolder) + ")");
    tagAllBtn.setColour(juce::TextButton::buttonColourId,
                        allActive ? getLaneAccent().withAlpha(light ? 0.18f : 0.26f) : AnatomyColors::knobTrack);
    tagAllBtn.setColour(juce::TextButton::textColourOffId,
                        allActive ? AnatomyColors::emphasisColour(getLaneAccent(), 0.14f) : AnatomyColors::textDim);

    for (int i = 0; i < SampleTag::kNumTags; ++i)
    {
        const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(i)];
        const bool active = (activeTagMask & bit) != 0u;
        const juce::Colour col = FolderMenuHelper::getTagColour(bit);
        auto& btn = tagBtns[static_cast<size_t>(i)];
        btn.setButtonText(juce::String(SampleTag::getName(bit)) + " (" + juce::String(tagCounts[static_cast<size_t>(i)]) + ")");
        btn.setColour(juce::TextButton::buttonColourId, active ? col.withAlpha(light ? 0.18f : 0.26f) : AnatomyColors::knobTrack);
        btn.setColour(juce::TextButton::textColourOffId, active ? AnatomyColors::emphasisColour(col, 0.14f) : AnatomyColors::textDim);
    }
}

void SampleBrowserOverlay::updateSyncRndButtonText()
{
    if (activeLaneIndex < 1)
        return;
    const uint32_t rndMask = processor.getSampleFolderManager().getRandomTagMask(activeLaneIndex);
    const juce::String summary = FolderMenuHelper::formatTagMaskSummary(rndMask);
    const bool matchesBrowser = (rndMask == activeTagMask);
    syncRndBtn.setButtonText("RND: " + summary);
    syncRndBtn.setColour(juce::TextButton::buttonColourId,
                         matchesBrowser ? getLaneAccent().withAlpha(AnatomyColors::isLight ? 0.18f : 0.22f) : AnatomyColors::knobTrack);
    syncRndBtn.setColour(juce::TextButton::textColourOffId,
                         matchesBrowser ? AnatomyColors::emphasisColour(getLaneAccent(), 0.14f) : AnatomyColors::text);
}

void SampleBrowserOverlay::auditionSelectedRow()
{
    const int row = listBox.getSelectedRow();
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;

    const auto& meta = allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])];
    lastAuditionedPath = meta.fullPath;
    const bool ok = processor.getAuditionPlayer().previewFile(juce::File(meta.fullPath), formatManager);
    if (ok)
    {
        previewErrorText.clear();
    }
    else
    {
        processor.getAuditionPlayer().stop();
        previewErrorText = "Unsupported / unreadable file";
    }
    listBox.repaint();
    repaint();
}

void SampleBrowserOverlay::loadSelectedRow()
{
    const int row = listBox.getSelectedRow();
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;

    const auto& meta = allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])];
    const juce::File file(meta.fullPath);
    if (!file.existsAsFile()) return;

    processor.getAuditionPlayer().stop();
    if (onSampleChosen)
        onSampleChosen(activeLaneIndex, file);

    if (!keepOpenOnLoad)
        closeBrowser();
}

void SampleBrowserOverlay::launchOsFileChooser()
{
    juce::File startDir;
    auto lastFile = processor.getLastLoadedFile(activeLaneIndex);
    if (lastFile.existsAsFile())
        startDir = lastFile.getParentDirectory();
    else if (auto fullMixFile = processor.getLastLoadedFile(0); fullMixFile.existsAsFile())
        startDir = fullMixFile.getParentDirectory();
    else
        startDir = juce::File::getSpecialLocation(juce::File::userMusicDirectory);

    fileChooser = std::make_unique<juce::FileChooser>(
        "Select Audio Sample for " + getLaneTitle(),
        startDir,
        "*.wav;*.aif;*.aiff;*.flac;*.mp3");

    juce::Component::SafePointer<SampleBrowserOverlay> safeThis(this);
    fileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc)
        {
            if (safeThis == nullptr) return;
            auto file = fc.getResult();
            if (file.existsAsFile())
            {
                safeThis->processor.getAuditionPlayer().stop();
                if (safeThis->onSampleChosen)
                    safeThis->onSampleChosen(safeThis->activeLaneIndex, file);
                safeThis->closeBrowser();
            }
        });
}

void SampleBrowserOverlay::showRowContextMenu(int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;
    const auto meta = allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])];

    juce::PopupMenu menu;
    constexpr int kLoad      = 1;
    constexpr int kPlay      = 2;
    constexpr int kReveal    = 3;
    constexpr int kResetAuto = 4;
    constexpr int kTagBase   = 100;

    menu.addSectionHeader(meta.fileName);
    menu.addItem(kLoad, "Load into " + getLaneTitle());
    menu.addItem(kPlay, "Audition Preview");
    menu.addSeparator();

    juce::PopupMenu tagSub;
    for (int t = 0; t < SampleTag::kNumTags; ++t)
    {
        const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(t)];
        tagSub.addItem(kTagBase + t, SampleTag::getName(bit), true, (meta.tagMask & bit) != 0u);
    }
    tagSub.addSeparator();
    tagSub.addItem(kResetAuto, "Reset to Auto-Tag");
    menu.addSubMenu(meta.userLocked ? "Edit Tags [Locked]" : "Edit Tags", tagSub);

    menu.addSeparator();
    menu.addItem(kReveal, "Reveal in Explorer");

    juce::Component::SafePointer<SampleBrowserOverlay> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, meta](int res) {
        if (safeThis == nullptr || res == 0) return;

        if (res == kLoad)
            safeThis->loadSelectedRow();
        else if (res == kPlay)
            safeThis->auditionSelectedRow();
        else if (res == kReveal)
            juce::File(meta.fullPath).revealToUser();
        else if (res == kResetAuto)
        {
            safeThis->processor.getSampleFolderManager().resetAutoTagForFile(meta.fullPath);
            safeThis->refreshFromLibrary(true);
        }
        else if (res >= kTagBase && res < kTagBase + SampleTag::kNumTags)
        {
            const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(res - kTagBase)];
            safeThis->processor.getSampleFolderManager().toggleManualTagBit(meta.fullPath, bit);
            safeThis->refreshFromLibrary(true);
        }
    });
}

// --- ListBoxModel ---
int SampleBrowserOverlay::getNumRows()
{
    return static_cast<int>(filteredIndices.size());
}

void SampleBrowserOverlay::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(filteredIndices.size()))
        return;

    const auto& meta = allLaneSamples[static_cast<size_t>(filteredIndices[static_cast<size_t>(rowNumber)])];
    const juce::Colour accent = getLaneAccent();
    const bool isPlayingThis = processor.getAuditionPlayer().isPlaying()
                            && lastAuditionedPath.equalsIgnoreCase(meta.fullPath);

    // 背景
    if (rowIsSelected)
        g.fillAll(accent.withAlpha(0.18f));
    else if ((rowNumber & 1) == 1)
        g.fillAll(AnatomyColors::panel.withAlpha(0.35f));

    // 試聴進行プログレス下地
    if (isPlayingThis)
    {
        const float prog = processor.getAuditionPlayer().getPlayProgress();
        g.setColour(accent.withAlpha(0.14f));
        g.fillRect(0.0f, 0.0f, static_cast<float>(width) * prog, static_cast<float>(height));
    }

    // 選択左バー
    if (rowIsSelected)
    {
        g.setColour(accent);
        g.fillRect(0, 1, 3, height - 2);
    }

    // 再生インジケータ (左 26px)
    g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    g.setColour(isPlayingThis ? accent : AnatomyColors::textDim.withAlpha(rowIsSelected ? 0.85f : 0.35f));
    g.drawText(isPlayingThis ? ">" : ".", 6, 0, 18, height, juce::Justification::centred);

    // 右端レイアウト: [TONE BAR 84px] [LEN 56px] [TAGS 210px]
    const int toneW = 84;
    const int lenW  = 56;
    const int tagsW = 216;
    const int toneX = width - toneW - 10;
    const int lenX  = toneX - lenW - 8;
    const int tagsX = lenX - tagsW - 8;
    const int nameX = 28;
    const int nameW = std::max(80, tagsX - nameX - 10);

    const bool isUnreadable = meta.analyzed && (meta.durationSec <= 0.0f);

    // サンプル名 + 親フォルダ名
    const int mainW = static_cast<int>(nameW * 0.68f);
    g.setFont(juce::Font(juce::FontOptions(12.0f, rowIsSelected ? juce::Font::bold : juce::Font::plain)));
    g.setColour(isUnreadable ? AnatomyColors::textDim.withAlpha(0.65f)
                             : (rowIsSelected ? AnatomyColors::text : AnatomyColors::text.withAlpha(0.90f)));
    g.drawText(meta.fileName, nameX, 0, mainW, height, juce::Justification::centredLeft, true);

    g.setFont(juce::Font(juce::FontOptions(10.0f)));
    g.setColour(AnatomyColors::textDim.withAlpha(0.75f));
    g.drawText(meta.folderName, nameX + mainW + 6, 0, std::max(30, nameW - mainW - 6), height,
               juce::Justification::centredLeft, true);

    // タグバッジ描画
    if (!meta.analyzed)
    {
        g.setFont(juce::Font(juce::FontOptions(10.0f)));
        g.setColour(AnatomyColors::textDim.withAlpha(0.6f));
        g.drawText("Analyzing...", tagsX, 0, tagsW, height, juce::Justification::centredLeft);
    }
    else if (isUnreadable)
    {
        const int bh = 17;
        const int by = (height - bh) / 2;
        const int bw = 82;
        g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
        g.setColour(AnatomyColors::rose.withAlpha(0.18f));
        g.fillRoundedRectangle(static_cast<float>(tagsX), static_cast<float>(by),
                               static_cast<float>(bw), static_cast<float>(bh), 4.0f);
        g.setColour(AnatomyColors::rose.withAlpha(0.75f));
        g.drawRoundedRectangle(static_cast<float>(tagsX) + 0.5f, static_cast<float>(by) + 0.5f,
                               static_cast<float>(bw) - 1.0f, static_cast<float>(bh) - 1.0f, 4.0f, 1.0f);
        g.setColour(AnatomyColors::rose);
        g.drawText("UNREADABLE", tagsX, by, bw, bh, juce::Justification::centred);
    }
    else
    {
        int bx = tagsX;
        const int bh = 17;
        const int by = (height - bh) / 2;
        g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));

        for (uint32_t bit : SampleTag::kAllBits)
        {
            if ((meta.tagMask & bit) == 0u) continue;
            const juce::String txt = juce::String(SampleTag::getShortBadge(bit)) + (meta.userLocked ? "*" : "");
            const int bw = std::max(32, static_cast<int>(txt.length()) * 7 + 10);
            if (bx + bw > tagsX + tagsW) break;

            const juce::Colour tc = FolderMenuHelper::getTagColour(bit);
            const juce::Colour badgeInk = AnatomyColors::isLight ? tc.darker(0.18f) : tc;
            g.setColour(tc.withAlpha(AnatomyColors::isLight ? 0.14f : 0.18f));
            g.fillRoundedRectangle(static_cast<float>(bx), static_cast<float>(by),
                                   static_cast<float>(bw), static_cast<float>(bh), 4.0f);
            g.setColour(tc.withAlpha(0.78f));
            g.drawRoundedRectangle(static_cast<float>(bx) + 0.5f, static_cast<float>(by) + 0.5f,
                                   static_cast<float>(bw) - 1.0f, static_cast<float>(bh) - 1.0f, 4.0f, 1.0f);
            g.setColour(badgeInk);
            g.drawText(txt, bx, by, bw, bh, juce::Justification::centred);
            bx += bw + 4;
        }
    }

    // 長さ表示
    g.setFont(juce::Font(juce::FontOptions(10.5f)));
    g.setColour(AnatomyColors::textDim);
    const juce::String durTxt = (meta.durationSec > 0.0f)
        ? (juce::String(meta.durationSec, meta.durationSec < 10.0f ? 2 : 1) + "s")
        : "--";
    g.drawText(durTxt, lenX, 0, lenW, height, juce::Justification::centredRight);

    // 明るさ (周波数重心) メーターバー
    const float barY = static_cast<float>(height) * 0.5f - 3.0f;
    const float barH = 6.0f;
    g.setColour(AnatomyColors::knobTrack);
    g.fillRoundedRectangle(static_cast<float>(toneX), barY, static_cast<float>(toneW), barH, 3.0f);

    if (meta.analyzed)
    {
        const float b = juce::jlimit(0.0f, 1.0f, meta.brightness);
        const juce::Colour toneCol = (b < 0.35f) ? AnatomyColors::lavender
                                   : ((b < 0.70f) ? AnatomyColors::mint : AnatomyColors::peach);
        const float fillW = std::max(6.0f, static_cast<float>(toneW) * b);
        g.setColour(toneCol.withAlpha(0.85f));
        g.fillRoundedRectangle(static_cast<float>(toneX), barY, fillW, barH, 3.0f);
    }

    // 行セパレータ
    g.setColour(AnatomyColors::panelLine.withAlpha(0.45f));
    g.fillRect(0, height - 1, width, 1);
}

void SampleBrowserOverlay::listBoxItemClicked(int row, const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown())
    {
        listBox.selectRow(row, true, false);
        showRowContextMenu(row, e);
        return;
    }

    // 同一クリック内で selectedRowsChanged が既に試聴開始した直後は二重発火を抑止し、
    // 既に選択済みの行を再クリックした場合のみワンクリック試聴をリトリガーする
    if (autoPlayEnabled)
    {
        const juce::int64 now = juce::Time::currentTimeMillis();
        if (!(row == lastSelectionChangedRow && (now - lastSelectionChangedMs) < 150))
            auditionSelectedRow();
    }
}

void SampleBrowserOverlay::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    listBox.selectRow(row, true, false);
    loadSelectedRow();
}

void SampleBrowserOverlay::selectedRowsChanged(int lastRowSelected)
{
    lastSelectionChangedRow = lastRowSelected;
    lastSelectionChangedMs = juce::Time::currentTimeMillis();
    if (autoPlayEnabled && lastRowSelected >= 0)
        auditionSelectedRow();
}

void SampleBrowserOverlay::returnKeyPressed(int lastRowSelected)
{
    if (lastRowSelected >= 0)
        loadSelectedRow();
}

void SampleBrowserOverlay::mouseDown(const juce::MouseEvent& e)
{
    // カード外 (半透明背景) クリックで閉じる
    if (!getCardBounds().contains(e.getPosition()))
        closeBrowser();
}

bool SampleBrowserOverlay::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        closeBrowser();
        return true;
    }
    if (key == juce::KeyPress::spaceKey && !searchEditor.hasKeyboardFocus(true))
    {
        if (processor.getAuditionPlayer().isPlaying())
            processor.getAuditionPlayer().stop();
        else
            auditionSelectedRow();
        return true;
    }
    return false;
}

void SampleBrowserOverlay::paint(juce::Graphics& g)
{
    // 半透明バックドロップ
    g.fillAll(juce::Colours::black.withAlpha(AnatomyColors::isLight ? 0.44f : 0.72f));

    const auto card = getCardBounds();
    const auto cardF = card.toFloat();
    const juce::Colour accent = getLaneAccent();

    // カード本体背景 & 外枠
    g.setColour(AnatomyColors::bg);
    g.fillRoundedRectangle(cardF, 10.0f);
    g.setColour(accent.withAlpha(0.80f));
    g.drawRoundedRectangle(cardF.reduced(0.5f), 10.0f, 1.5f);

    // ヘッダー仕切り線
    g.setColour(AnatomyColors::panelLine);
    g.fillRect(card.getX() + 12, card.getY() + 46, card.getWidth() - 24, 1);

    // レーンタイトルバッジ
    g.setFont(juce::Font(juce::FontOptions(13.0f, juce::Font::bold)));
    g.setColour(accent);
    g.drawText(getLaneTitle() + "  SMART BROWSER", card.getX() + 16, card.getY() + 12, 210, 22,
               juce::Justification::centredLeft);

    // カラムヘッダーバー
    const int colY = card.getY() + 86;
    const int listX = card.getX() + 12;
    const int listW = card.getWidth() - 24;
    g.setColour(AnatomyColors::panel);
    g.fillRect(listX, colY, listW, 22);
    g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    g.setColour(AnatomyColors::textDim);

    const int toneW = 84, lenW = 56, tagsW = 216;
    const int toneX = listX + listW - toneW - 10;
    const int lenX  = toneX - lenW - 8;
    const int tagsX = lenX - tagsW - 8;
    g.drawText("SAMPLE / FOLDER", listX + 28, colY, 260, 22, juce::Justification::centredLeft);
    g.drawText("AUTO TAGS (Right-click to edit)", tagsX, colY, tagsW, 22, juce::Justification::centredLeft);
    g.drawText("LEN", lenX, colY, lenW, 22, juce::Justification::centredRight);
    g.drawText("TONE", toneX, colY, toneW, 22, juce::Justification::centred);

    // 空状態ガイド
    if (filteredIndices.empty())
    {
        const auto listArea = listBox.getBounds();
        g.setFont(juce::Font(juce::FontOptions(13.0f)));
        g.setColour(AnatomyColors::textDim);
        if (processor.getSampleFolderManager().getFolderCount() == 0)
        {
            g.drawText("No folders registered yet.\nClick [+ FOLDER] to index your sample library, or [OS FILE...] to pick a single file.",
                       listArea.reduced(24), juce::Justification::centred);
        }
        else
        {
            g.drawText("No samples match the current tag / search filter.\nClick [ALL] to browse all samples in your shared library.",
                       listArea.reduced(24), juce::Justification::centred);
        }
    }

    // フッター解析ステータス
    const int footY = card.getBottom() - 44;
    g.setColour(AnatomyColors::panelLine);
    g.fillRect(card.getX() + 12, footY - 2, card.getWidth() - 24, 1);

    auto& mgr = processor.getSampleFolderManager();
    const int totalLib = mgr.getTotalLibraryFileCount();
    const int doneLib  = mgr.getAnalyzedFileCount();
    const bool isScan  = mgr.isScanning();

    g.setFont(juce::Font(juce::FontOptions(10.0f)));
    if (isScan && totalLib > 0)
    {
        const float pct = juce::jlimit(0.0f, 1.0f, static_cast<float>(doneLib) / static_cast<float>(totalLib));
        g.setColour(accent);
        g.drawText("Analyzing " + juce::String(doneLib) + " / " + juce::String(totalLib)
                   + " (" + juce::String(juce::roundToInt(pct * 100.0f)) + "%)",
                   card.getX() + 16, footY + 4, 200, 16, juce::Justification::centredLeft);

        g.setColour(AnatomyColors::knobTrack);
        g.fillRoundedRectangle(static_cast<float>(card.getX() + 16), static_cast<float>(footY + 24), 190.0f, 6.0f, 3.0f);
        g.setColour(accent);
        g.fillRoundedRectangle(static_cast<float>(card.getX() + 16), static_cast<float>(footY + 24), 190.0f * pct, 6.0f, 3.0f);
    }
    else if (previewErrorText.isNotEmpty())
    {
        g.setColour(AnatomyColors::rose);
        g.drawText(previewErrorText, card.getX() + 16, footY + 10, 200, 20, juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour(AnatomyColors::textDim);
        g.drawText("Showing " + juce::String(static_cast<int>(filteredIndices.size()))
                   + " / " + juce::String(totalCountForCurrentFolder) + " samples",
                   card.getX() + 16, footY + 10, 200, 20, juce::Justification::centredLeft);
    }
}

void SampleBrowserOverlay::resized()
{
    const auto card = getCardBounds();
    const int cx = card.getX();
    const int cy = card.getY();
    const int cw = card.getWidth();
    const int ch = card.getHeight();

    // --- 1. ヘッダー行 (Y = cy + 10, H = 26) ---
    const int hy = cy + 10;
    int rx = cx + cw - 12;
    rx -= 28; closeBtn.setBounds(rx, hy, 28, 26);
    rx -= (6 + 76); osFileBtn.setBounds(rx, hy, 76, 26);
    rx -= (6 + 78); addFolderBtn.setBounds(rx, hy, 78, 26);
    rx -= (8 + 185); folderCombo.setBounds(rx, hy, 185, 26);

    const int searchX = cx + 224;
    const int searchW = std::max(120, rx - 8 - 24 - searchX);
    searchEditor.setBounds(searchX, hy, searchW, 26);
    clearSearchBtn.setBounds(searchX + searchW + 2, hy, 22, 26);

    // --- 2. タグフィルタバー (Y = cy + 54, H = 24) ---
    const int ty = cy + 54;
    const int sortW = 148;
    sortCombo.setBounds(cx + cw - 12 - sortW, ty, sortW, 24);

    const int tagAreaX = cx + 12;
    const int tagAreaW = (cx + cw - 12 - sortW - 10) - tagAreaX;
    const int numTagButtons = 1 + SampleTag::kNumTags; // ALL + 7 tags
    const int tagGap = 4;
    const int tagBtnW = std::max(64, (tagAreaW - tagGap * (numTagButtons - 1)) / numTagButtons);

    int tx = tagAreaX;
    tagAllBtn.setBounds(tx, ty, tagBtnW, 24);
    tx += tagBtnW + tagGap;
    for (int i = 0; i < SampleTag::kNumTags; ++i)
    {
        tagBtns[static_cast<size_t>(i)].setBounds(tx, ty, tagBtnW, 24);
        tx += tagBtnW + tagGap;
    }

    // --- 3. 仮想リスト (Y = cy + 108 .. bottom - 50) ---
    listBox.setBounds(cx + 12, cy + 108, cw - 24, ch - 108 - 50);

    // --- 4. フッターバー (Y = cy + ch - 38, H = 26) ---
    const int fy = cy + ch - 38;
    rescanBtn.setBounds(cx + 218, fy, 64, 26);

    // 中央: 試聴コントロール
    int px = cx + 296;
    playBtn.setBounds(px, fy, 52, 26); px += 56;
    stopBtn.setBounds(px, fy, 50, 26); px += 56;
    autoPlayToggle.setBounds(px, fy, 64, 26); px += 66;
    volSlider.setBounds(px, fy + 2, 92, 22);

    // 右側: SYNC RND + KEEP + LOAD
    int frx = cx + cw - 12;
    frx -= 76; loadBtn.setBounds(frx, fy, 76, 26);
    frx -= (8 + 64); keepOpenToggle.setBounds(frx, fy, 64, 26);
    frx -= (8 + 116); syncRndBtn.setBounds(frx, fy, 116, 26);
}
