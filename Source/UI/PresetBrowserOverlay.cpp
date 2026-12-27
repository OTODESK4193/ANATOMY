// ==========================================
// File: PresetBrowserOverlay.cpp
// ANATOMY 独自プリセットブラウザ実装
// ==========================================
#include "PresetBrowserOverlay.h"
#include <algorithm>

PresetBrowserOverlay::PresetBrowserOverlay(AnatomyAudioProcessor& p)
    : processor(p)
{
    setWantsKeyboardFocus(true);
    setVisible(false);

    searchEditor.setTextToShowWhenEmpty("Search preset name...", AnatomyColors::textDim);
    searchEditor.onTextChange = [this] { applyFiltersAndSort(false); };
    searchEditor.onEscapeKey  = [this] { closeBrowser(); };
    addAndMakeVisible(searchEditor);

    clearSearchBtn.onClick = [this] {
        searchEditor.clear();
        applyFiltersAndSort(false);
    };
    addAndMakeVisible(clearSearchBtn);

    folderBtn.setTooltip("Open presets folder in Explorer");
    folderBtn.onClick = [] { PresetManager::getPresetsDirectory().revealToUser(); };
    addAndMakeVisible(folderBtn);

    importBtn.setTooltip("Import a preset file (.anat) from anywhere");
    importBtn.onClick = [this] { importPresetDialog(); };
    addAndMakeVisible(importBtn);

    closeBtn.setTooltip("Close preset browser (Esc)");
    closeBtn.onClick = [this] { closeBrowser(); };
    addAndMakeVisible(closeBtn);

    filterAllBtn.onClick = [this] { modeFilter = 0; updateFilterButtonStyles(); applyFiltersAndSort(false); };
    filterRefBtn.onClick = [this] { modeFilter = 1; updateFilterButtonStyles(); applyFiltersAndSort(false); };
    filterEmbBtn.onClick = [this] { modeFilter = 2; updateFilterButtonStyles(); applyFiltersAndSort(false); };
    addAndMakeVisible(filterAllBtn);
    addAndMakeVisible(filterRefBtn);
    addAndMakeVisible(filterEmbBtn);

    sortCombo.addItem("Sort: Name (A-Z)", 1);
    sortCombo.addItem("Sort: Newest", 2);
    sortCombo.addItem("Sort: Oldest", 3);
    sortCombo.addItem("Sort: Size", 4);
    sortCombo.setSelectedId(1, juce::dontSendNotification);
    sortCombo.onChange = [this] {
        sortMode = std::max(0, sortCombo.getSelectedId() - 1);
        applyFiltersAndSort(true);
    };
    addAndMakeVisible(sortCombo);

    listBox.setModel(this);
    listBox.setRowHeight(32);
    listBox.setMultipleSelectionEnabled(false);
    listBox.setOutlineThickness(1);
    addAndMakeVisible(listBox);

    nameEditor.setTextToShowWhenEmpty("Preset name...", AnatomyColors::textDim);
    nameEditor.onReturnKey = [this] { saveFromBar(); };
    nameEditor.onEscapeKey = [this] { closeBrowser(); };
    addAndMakeVisible(nameEditor);

    saveModeCombo.addItem("REF (Path)", 1);
    saveModeCombo.addItem("EMB (Audio)", 2);
    saveModeCombo.setSelectedId(1, juce::dontSendNotification);
    saveModeCombo.setTooltip("REF: Lightweight settings + file paths | EMB: Portable self-contained audio");
    addAndMakeVisible(saveModeCombo);

    saveBtn.setTooltip("Save current state as preset (Enter in name box)");
    saveBtn.onClick = [this] { saveFromBar(); };
    addAndMakeVisible(saveBtn);

    exportBtn.setTooltip("Export current state as a portable .anat file");
    exportBtn.onClick = [this] { exportPresetDialog(); };
    addAndMakeVisible(exportBtn);

    deleteBtn.setTooltip("Move selected preset to trash");
    deleteBtn.onClick = [this] { deleteSelectedRow(); };
    addAndMakeVisible(deleteBtn);

    loadBtn.setTooltip("Load selected preset (Enter / Double-click)");
    loadBtn.onClick = [this] { loadSelectedRow(); };
    addAndMakeVisible(loadBtn);

    updateThemeColors();
}

PresetBrowserOverlay::~PresetBrowserOverlay()
{
    listBox.setModel(nullptr);
}

juce::Rectangle<int> PresetBrowserOverlay::getCardBounds() const noexcept
{
    const int cw = std::min(920, getWidth() - 40);
    const int ch = std::min(620, getHeight() - 40);
    return juce::Rectangle<int>((getWidth() - cw) / 2, (getHeight() - ch) / 2, cw, ch);
}

juce::String PresetBrowserOverlay::formatSize(juce::int64 bytes)
{
    if (bytes >= 1024 * 1024)
        return juce::String(static_cast<double>(bytes) / (1024.0 * 1024.0), 2) + " MB";
    if (bytes >= 1024)
        return juce::String(std::max<juce::int64>(1, bytes / 1024)) + " KB";
    return juce::String(bytes) + " B";
}

void PresetBrowserOverlay::openBrowser(bool focusSaveName)
{
    statusMsg.clear();
    statusIsError = false;

    const auto cur = processor.getCurrentPresetFile();
    if (cur.existsAsFile())
        nameEditor.setText(cur.getFileNameWithoutExtension(), juce::dontSendNotification);
    else if (auto f0 = processor.getLastLoadedFile(0); f0.existsAsFile())
        nameEditor.setText(f0.getFileNameWithoutExtension(), juce::dontSendNotification);
    else if (nameEditor.getText().trim().isEmpty())
        nameEditor.setText("Untitled", juce::dontSendNotification);

    updateThemeColors();
    refreshList(true);

    setVisible(true);
    toFront(true);
    resized();

    if (focusSaveName)
    {
        nameEditor.grabKeyboardFocus();
        nameEditor.selectAll();
    }
    else
    {
        grabKeyboardFocus();
    }
    repaint();
}

void PresetBrowserOverlay::closeBrowser()
{
    setVisible(false);
}

void PresetBrowserOverlay::updateThemeColors()
{
    const juce::Colour accent = AnatomyColors::accentFull;
    const juce::Colour btnBg  = AnatomyColors::knobTrack;

    for (auto* ed : { &searchEditor, &nameEditor })
    {
        ed->setColour(juce::TextEditor::backgroundColourId, AnatomyColors::scopeBg);
        ed->setColour(juce::TextEditor::textColourId, AnatomyColors::text);
        ed->setColour(juce::TextEditor::outlineColourId, AnatomyColors::panelLine);
        ed->setColour(juce::TextEditor::focusedOutlineColourId, accent);
        ed->applyColourToAllText(AnatomyColors::text, true);
    }
    searchEditor.setTextToShowWhenEmpty("Search preset name...", AnatomyColors::textDim);
    nameEditor.setTextToShowWhenEmpty("Preset name...", AnatomyColors::textDim);

    auto styleBtn = [&](juce::TextButton& b, juce::Colour fg) {
        b.setColour(juce::TextButton::buttonColourId, btnBg);
        b.setColour(juce::TextButton::textColourOffId, fg);
    };

    styleBtn(clearSearchBtn, AnatomyColors::textDim);
    styleBtn(folderBtn,      AnatomyColors::textDim);
    styleBtn(importBtn,      AnatomyColors::text);
    styleBtn(closeBtn,       AnatomyColors::rose);
    styleBtn(exportBtn,      AnatomyColors::text);
    styleBtn(deleteBtn,      AnatomyColors::rose);
    styleBtn(loadBtn,        AnatomyColors::accentTransient);

    saveBtn.setColour(juce::TextButton::buttonColourId, accent);
    saveBtn.setColour(juce::TextButton::textColourOffId, AnatomyColors::contrastTextFor(accent));

    for (auto* cb : { &sortCombo, &saveModeCombo })
    {
        cb->setColour(juce::ComboBox::backgroundColourId, AnatomyColors::scopeBg);
        cb->setColour(juce::ComboBox::textColourId, AnatomyColors::text);
        cb->setColour(juce::ComboBox::outlineColourId, AnatomyColors::panelLine);
        cb->setColour(juce::ComboBox::arrowColourId, AnatomyColors::textDim);
    }

    listBox.setColour(juce::ListBox::backgroundColourId, AnatomyColors::scopeBg);
    listBox.setColour(juce::ListBox::outlineColourId, AnatomyColors::panelLine);

    updateFilterButtonStyles();
    listBox.repaint();
    repaint();
}

void PresetBrowserOverlay::refreshList(bool preserveSelection)
{
    allEntries.clear();
    countRef = 0;
    countEmb = 0;

    auto files = PresetManager::listPresetFiles();
    allEntries.reserve(files.size());
    for (const auto& f : files)
    {
        Entry e;
        e.file      = f;
        e.name      = f.getFileNameWithoutExtension();
        e.embedded  = PresetManager::isPresetEmbedded(f);
        e.sizeBytes = f.getSize();
        e.modified  = f.getLastModificationTime();
        if (e.embedded) ++countEmb; else ++countRef;
        allEntries.push_back(std::move(e));
    }

    applyFiltersAndSort(preserveSelection);
}

void PresetBrowserOverlay::applyFiltersAndSort(bool preserveSelection)
{
    juce::String prevPath;
    if (preserveSelection)
    {
        const int r = listBox.getSelectedRow();
        if (r >= 0 && r < static_cast<int>(filteredIndices.size()))
            prevPath = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(r)])].file.getFullPathName();
    }
    if (prevPath.isEmpty())
        prevPath = processor.getCurrentPresetFile().getFullPathName();

    filteredIndices.clear();
    const juce::String q = searchEditor.getText().trim().toLowerCase();

    for (int i = 0; i < static_cast<int>(allEntries.size()); ++i)
    {
        const auto& e = allEntries[static_cast<size_t>(i)];
        if (modeFilter == 1 && e.embedded)  continue;
        if (modeFilter == 2 && !e.embedded) continue;
        if (q.isNotEmpty() && !e.name.toLowerCase().contains(q)) continue;
        filteredIndices.push_back(i);
    }

    if (sortMode == 0)
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allEntries[static_cast<size_t>(a)].name.compareNatural(allEntries[static_cast<size_t>(b)].name) < 0;
        });
    else if (sortMode == 1)
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allEntries[static_cast<size_t>(a)].modified > allEntries[static_cast<size_t>(b)].modified;
        });
    else if (sortMode == 2)
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allEntries[static_cast<size_t>(a)].modified < allEntries[static_cast<size_t>(b)].modified;
        });
    else if (sortMode == 3)
        std::sort(filteredIndices.begin(), filteredIndices.end(), [this](int a, int b) {
            return allEntries[static_cast<size_t>(a)].sizeBytes > allEntries[static_cast<size_t>(b)].sizeBytes;
        });

    updateFilterButtonStyles();
    listBox.updateContent();

    bool restored = false;
    if (prevPath.isNotEmpty())
    {
        for (int r = 0; r < static_cast<int>(filteredIndices.size()); ++r)
        {
            if (allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(r)])].file.getFullPathName() == prevPath)
            {
                listBox.selectRow(r, true, false);
                restored = true;
                break;
            }
        }
    }
    if (!restored)
        listBox.deselectAllRows();

    listBox.repaint();
    repaint();
}

void PresetBrowserOverlay::updateFilterButtonStyles()
{
    const bool light = AnatomyColors::isLight;
    auto stylePill = [light](juce::TextButton& b, bool on, juce::Colour col, const juce::String& text) {
        b.setButtonText(text);
        b.setColour(juce::TextButton::buttonColourId, on ? col.withAlpha(light ? 0.20f : 0.26f) : AnatomyColors::knobTrack);
        b.setColour(juce::TextButton::textColourOffId, on ? AnatomyColors::emphasisColour(col, 0.14f) : AnatomyColors::textDim);
    };

    stylePill(filterAllBtn, modeFilter == 0, AnatomyColors::accentFull,      "ALL (" + juce::String(countRef + countEmb) + ")");
    stylePill(filterRefBtn, modeFilter == 1, AnatomyColors::accentTransient, "REF (" + juce::String(countRef) + ")");
    stylePill(filterEmbBtn, modeFilter == 2, AnatomyColors::peach,           "EMB (" + juce::String(countEmb) + ")");
}

void PresetBrowserOverlay::loadSelectedRow()
{
    const int row = listBox.getSelectedRow();
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;
    const auto file = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])].file;
    if (!file.existsAsFile()) return;

    if (onPresetLoadRequested)
        onPresetLoadRequested(file);
    closeBrowser();
}

void PresetBrowserOverlay::saveFromBar()
{
    const juce::String rawName = nameEditor.getText().trim();
    if (rawName.isEmpty())
    {
        statusMsg = "Enter a preset name.";
        statusIsError = true;
        repaint();
        return;
    }

    const bool embed = (saveModeCombo.getSelectedId() == 2);
    const auto target = PresetManager::makePresetFile(rawName);

    auto doSave = [this, target, embed]() {
        if (processor.savePresetToFile(target, embed))
        {
            statusMsg = "Saved: " + target.getFileNameWithoutExtension() + (embed ? " [EMB]" : " [REF]");
            statusIsError = false;
            refreshList(true);
            if (onPresetStateChanged) onPresetStateChanged();
        }
        else
        {
            statusMsg = "Failed to save preset.";
            statusIsError = true;
        }
        repaint();
    };

    if (target.existsAsFile())
    {
        juce::Component::SafePointer<PresetBrowserOverlay> safeThis(this);
        juce::AlertWindow::showOkCancelBox(
            juce::MessageBoxIconType::QuestionIcon,
            "Overwrite Preset",
            juce::String::fromUTF8("「") + target.getFileNameWithoutExtension() + juce::String::fromUTF8("」を上書き保存しますか？"),
            "Overwrite", "Cancel", this,
            juce::ModalCallbackFunction::create([safeThis, doSave](int res) {
                if (res == 1 && safeThis != nullptr) doSave();
            }));
    }
    else
    {
        doSave();
    }
}

void PresetBrowserOverlay::deleteSelectedRow()
{
    const int row = listBox.getSelectedRow();
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;
    const auto target = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])].file;
    if (!target.existsAsFile()) return;

    juce::Component::SafePointer<PresetBrowserOverlay> safeThis(this);
    juce::AlertWindow::showOkCancelBox(
        juce::MessageBoxIconType::QuestionIcon,
        "Delete Preset",
        juce::String::fromUTF8("プリセット「") + target.getFileNameWithoutExtension() + juce::String::fromUTF8("」をゴミ箱へ移動しますか？"),
        "Delete", "Cancel", this,
        juce::ModalCallbackFunction::create([safeThis, target](int res) {
            if (res != 1 || safeThis == nullptr) return;
            target.moveToTrash();
            if (safeThis->processor.getCurrentPresetFile() == target)
                safeThis->processor.setCurrentPresetFile({});
            safeThis->statusMsg = "Deleted: " + target.getFileNameWithoutExtension();
            safeThis->statusIsError = false;
            safeThis->refreshList(false);
            if (safeThis->onPresetStateChanged) safeThis->onPresetStateChanged();
            safeThis->repaint();
        }));
}

void PresetBrowserOverlay::exportPresetDialog()
{
    const juce::String def = nameEditor.getText().trim().isNotEmpty() ? nameEditor.getText().trim() : juce::String("MyPreset");
    fileChooser = std::make_unique<juce::FileChooser>(
        "Export ANATOMY Preset (.anat)",
        PresetManager::getPresetsDirectory().getChildFile(def + ".anat"),
        "*.anat");

    juce::Component::SafePointer<PresetBrowserOverlay> safeThis(this);
    fileChooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr) return;
            auto f = fc.getResult();
            if (f != juce::File())
            {
                if (!f.hasFileExtension(".anat")) f = f.withFileExtension(".anat");
                const bool ok = safeThis->processor.savePresetToFile(f, true);
                safeThis->statusMsg = ok ? ("Exported: " + f.getFileName()) : "Export failed.";
                safeThis->statusIsError = !ok;
                safeThis->refreshList(true);
                if (safeThis->onPresetStateChanged) safeThis->onPresetStateChanged();
                safeThis->repaint();
            }
        });
}

void PresetBrowserOverlay::importPresetDialog()
{
    fileChooser = std::make_unique<juce::FileChooser>(
        "Import ANATOMY Preset (.anat)",
        PresetManager::getPresetsDirectory(),
        "*.anat");

    juce::Component::SafePointer<PresetBrowserOverlay> safeThis(this);
    fileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr) return;
            auto f = fc.getResult();
            if (f.existsAsFile())
            {
                if (safeThis->onPresetLoadRequested)
                    safeThis->onPresetLoadRequested(f);
                safeThis->closeBrowser();
            }
        });
}

void PresetBrowserOverlay::showRowContextMenu(int row)
{
    if (row < 0 || row >= static_cast<int>(filteredIndices.size())) return;
    const auto entry = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(row)])];

    juce::PopupMenu menu;
    menu.addSectionHeader(entry.name);
    menu.addItem(1, "Load Preset");
    menu.addSeparator();
    menu.addItem(2, "Overwrite with Current State [REF]");
    menu.addItem(3, "Overwrite with Current State [EMB]");
    menu.addSeparator();
    menu.addItem(4, "Reveal in Explorer");
    menu.addItem(5, "Delete Preset");

    juce::Component::SafePointer<PresetBrowserOverlay> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, entry](int res) {
        if (safeThis == nullptr || res == 0) return;
        if (res == 1)      safeThis->loadSelectedRow();
        else if (res == 2 || res == 3)
        {
            const bool emb = (res == 3);
            if (safeThis->processor.savePresetToFile(entry.file, emb))
            {
                safeThis->statusMsg = "Overwritten: " + entry.name + (emb ? " [EMB]" : " [REF]");
                safeThis->statusIsError = false;
                safeThis->refreshList(true);
                if (safeThis->onPresetStateChanged) safeThis->onPresetStateChanged();
            }
        }
        else if (res == 4) entry.file.revealToUser();
        else if (res == 5) safeThis->deleteSelectedRow();
    });
}

// --- ListBoxModel ---
int PresetBrowserOverlay::getNumRows()
{
    return static_cast<int>(filteredIndices.size());
}

void PresetBrowserOverlay::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(filteredIndices.size())) return;

    const auto& entry = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(rowNumber)])];
    const bool isCurrent = (entry.file == processor.getCurrentPresetFile());
    const juce::Colour accent = AnatomyColors::accentFull;

    if (rowIsSelected)
        g.fillAll(accent.withAlpha(AnatomyColors::isLight ? 0.18f : 0.22f));
    else if ((rowNumber & 1) == 1)
        g.fillAll(AnatomyColors::panel.withAlpha(0.35f));

    if (rowIsSelected)
    {
        g.setColour(accent);
        g.fillRect(0, 1, 3, height - 2);
    }

    // 右側カラム: [DATE 120] [SIZE 72] [MODE 58]
    const int dateW = 120;
    const int sizeW = 72;
    const int modeW = 58;
    const int dateX = width - dateW - 10;
    const int sizeX = dateX - sizeW - 8;
    const int modeX = sizeX - modeW - 10;

    // 活性ドット
    if (isCurrent)
    {
        g.setColour(accent);
        g.fillEllipse(10.0f, static_cast<float>(height) * 0.5f - 3.0f, 6.0f, 6.0f);
    }
    else
    {
        g.setColour(AnatomyColors::textDim.withAlpha(0.30f));
        g.drawEllipse(10.0f, static_cast<float>(height) * 0.5f - 3.0f, 6.0f, 6.0f, 1.0f);
    }

    // プリセット名
    g.setFont(AnatomyColors::uiFont(12.2f, rowIsSelected || isCurrent));
    g.setColour(isCurrent ? AnatomyColors::emphasisColour(accent, 0.14f) : AnatomyColors::text);
    g.drawText(entry.name, 26, 0, std::max(80, modeX - 36), height, juce::Justification::centredLeft, true);

    // モードバッジ ([REF] / [EMB])
    const juce::Colour badgeCol = entry.embedded ? AnatomyColors::peach : AnatomyColors::accentTransient;
    const juce::Rectangle<float> br(static_cast<float>(modeX), static_cast<float>(height - 18) * 0.5f, 46.0f, 18.0f);
    g.setColour(badgeCol.withAlpha(AnatomyColors::isLight ? 0.15f : 0.20f));
    g.fillRoundedRectangle(br, 3.5f);
    g.setColour(badgeCol.withAlpha(0.80f));
    g.drawRoundedRectangle(br.reduced(0.5f), 3.5f, 0.9f);
    g.setFont(AnatomyColors::monoFont(8.8f, true));
    g.setColour(AnatomyColors::emphasisColour(badgeCol, 0.14f));
    g.drawText(entry.embedded ? "EMB" : "REF", br.toNearestInt(), juce::Justification::centred);

    // サイズ
    g.setFont(AnatomyColors::monoFont(10.0f, false));
    g.setColour(AnatomyColors::textDim);
    g.drawText(formatSize(entry.sizeBytes), sizeX, 0, sizeW, height, juce::Justification::centredRight);

    // 更新日時
    g.drawText(entry.modified.formatted("%Y-%m-%d %H:%M"), dateX, 0, dateW, height, juce::Justification::centredRight);

    // セパレータ
    g.setColour(AnatomyColors::panelLine.withAlpha(0.45f));
    g.fillRect(0, height - 1, width, 1);
}

void PresetBrowserOverlay::listBoxItemClicked(int row, const juce::MouseEvent& e)
{
    if (e.mods.isRightButtonDown())
    {
        listBox.selectRow(row, true, false);
        showRowContextMenu(row);
    }
}

void PresetBrowserOverlay::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    listBox.selectRow(row, true, false);
    loadSelectedRow();
}

void PresetBrowserOverlay::selectedRowsChanged(int lastRowSelected)
{
    if (lastRowSelected >= 0 && lastRowSelected < static_cast<int>(filteredIndices.size()))
    {
        const auto& e = allEntries[static_cast<size_t>(filteredIndices[static_cast<size_t>(lastRowSelected)])];
        nameEditor.setText(e.name, juce::dontSendNotification);
    }
}

void PresetBrowserOverlay::returnKeyPressed(int lastRowSelected)
{
    if (lastRowSelected >= 0)
        loadSelectedRow();
}

void PresetBrowserOverlay::mouseDown(const juce::MouseEvent& e)
{
    if (!getCardBounds().contains(e.getPosition()))
        closeBrowser();
}

bool PresetBrowserOverlay::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        closeBrowser();
        return true;
    }
    return false;
}

void PresetBrowserOverlay::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colours::black.withAlpha(AnatomyColors::isLight ? 0.44f : 0.72f));

    const auto card = getCardBounds();
    const auto cardF = card.toFloat();
    const juce::Colour accent = AnatomyColors::accentFull;

    g.setColour(AnatomyColors::bg);
    g.fillRoundedRectangle(cardF, 10.0f);
    g.setColour(accent.withAlpha(0.82f));
    g.drawRoundedRectangle(cardF.reduced(0.5f), 10.0f, 1.5f);

    // ヘッダー仕切り線
    g.setColour(AnatomyColors::panelLine);
    g.fillRect(card.getX() + 12, card.getY() + 46, card.getWidth() - 24, 1);

    // タイトル
    g.setFont(AnatomyColors::monoFont(12.5f, true));
    g.setColour(accent);
    g.drawText("PRESET BROWSER", card.getX() + 16, card.getY() + 12, 160, 22, juce::Justification::centredLeft);

    // カラムヘッダー
    const int colY  = card.getY() + 86;
    const int listX = card.getX() + 12;
    const int listW = card.getWidth() - 24;
    g.setColour(AnatomyColors::panel);
    g.fillRect(listX, colY, listW, 22);
    g.setFont(AnatomyColors::monoFont(9.2f, true));
    g.setColour(AnatomyColors::textDim);

    const int dateW = 120, sizeW = 72, modeW = 58;
    const int dateX = listX + listW - dateW - 10;
    const int sizeX = dateX - sizeW - 8;
    const int modeX = sizeX - modeW - 10;

    g.drawText("PRESET NAME (Double-click to load / Right-click for menu)", listX + 26, colY, 380, 22, juce::Justification::centredLeft);
    g.drawText("MODE", modeX, colY, modeW, 22, juce::Justification::centredLeft);
    g.drawText("SIZE", sizeX, colY, sizeW, 22, juce::Justification::centredRight);
    g.drawText("MODIFIED", dateX, colY, dateW, 22, juce::Justification::centredRight);

    // 空状態ガイド
    if (filteredIndices.empty())
    {
        g.setFont(AnatomyColors::uiFont(12.5f, false));
        g.setColour(AnatomyColors::textDim);
        const juce::String msg = allEntries.empty()
            ? "No presets saved yet.\nEnter a name below, choose REF (Path) or EMB (Portable Audio), and click [SAVE]."
            : "No presets match the current filter / search query.";
        g.drawText(msg, listBox.getBounds().reduced(24), juce::Justification::centred);
    }

    // フッター区切り線 + ステータス表示
    const int footY = card.getBottom() - 52;
    g.setColour(AnatomyColors::panelLine);
    g.fillRect(card.getX() + 12, footY, card.getWidth() - 24, 1);

    if (statusMsg.isNotEmpty())
    {
        g.setFont(AnatomyColors::monoFont(9.2f, true));
        g.setColour(statusIsError ? AnatomyColors::rose : AnatomyColors::accentTransient);
        g.drawText(statusMsg, card.getX() + 16, footY + 3, card.getWidth() - 32, 13, juce::Justification::centredLeft, true);
    }
    else
    {
        g.setFont(AnatomyColors::monoFont(8.8f, false));
        g.setColour(AnatomyColors::textDim);
        g.drawText("Showing " + juce::String(static_cast<int>(filteredIndices.size()))
                   + " / " + juce::String(static_cast<int>(allEntries.size()))
                   + " presets  //  " + PresetManager::getPresetsDirectory().getFullPathName(),
                   card.getX() + 16, footY + 3, card.getWidth() - 32, 13, juce::Justification::centredLeft, true);
    }
}

void PresetBrowserOverlay::resized()
{
    const auto card = getCardBounds();
    const int cx = card.getX();
    const int cy = card.getY();
    const int cw = card.getWidth();
    const int ch = card.getHeight();

    // 1. ヘッダー行
    const int hy = cy + 10;
    int rx = cx + cw - 12;
    rx -= 28; closeBtn.setBounds(rx, hy, 28, 26);
    rx -= (6 + 76); importBtn.setBounds(rx, hy, 76, 26);
    rx -= (6 + 68); folderBtn.setBounds(rx, hy, 68, 26);

    const int searchX = cx + 178;
    const int searchW = std::max(120, rx - 10 - 24 - searchX);
    searchEditor.setBounds(searchX, hy, searchW, 26);
    clearSearchBtn.setBounds(searchX + searchW + 2, hy, 22, 26);

    // 2. フィルタバー
    const int ty = cy + 54;
    const int sortW = 148;
    sortCombo.setBounds(cx + cw - 12 - sortW, ty, sortW, 24);

    int tx = cx + 12;
    filterAllBtn.setBounds(tx, ty, 82, 24); tx += 87;
    filterRefBtn.setBounds(tx, ty, 82, 24); tx += 87;
    filterEmbBtn.setBounds(tx, ty, 82, 24);

    // 3. リスト
    listBox.setBounds(cx + 12, cy + 108, cw - 24, ch - 108 - 58);

    // 4. フッター (統合セーブバー)
    const int fy = cy + ch - 34;
    int frx = cx + cw - 12;
    frx -= 68; loadBtn.setBounds(frx, fy, 68, 26);
    frx -= (6 + 68); deleteBtn.setBounds(frx, fy, 68, 26);
    frx -= (6 + 68); exportBtn.setBounds(frx, fy, 68, 26);

    int lx = cx + 12;
    const int saveW = 62;
    const int modeW = 112;
    const int nameW = std::max(140, frx - 16 - modeW - 6 - saveW - 6 - lx);
    nameEditor.setBounds(lx, fy, nameW, 26); lx += nameW + 6;
    saveModeCombo.setBounds(lx, fy, modeW, 26); lx += modeW + 6;
    saveBtn.setBounds(lx, fy, saveW, 26);
}
