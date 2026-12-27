// ==========================================
// File: PresetBrowserOverlay.h
// ANATOMY 独自プリセットブラウザ (SampleBrowserOverlay 同等 UI/UX)
// - 検索・モード絞込 (ALL / REF / EMB)・ソート
// - 統合セーブバー (名前入力 + Lightweight REF / Portable EMB 選択)
// - 右クリック管理 (Load / Overwrite / Export / Delete / Reveal)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../PluginProcessor.h"
#include "../DSP/PresetManager.h"
#include "ColorPalette.h"
#include <vector>
#include <functional>
#include <memory>

class PresetBrowserOverlay final : public juce::Component,
                                   public juce::ListBoxModel
{
public:
    explicit PresetBrowserOverlay(AnatomyAudioProcessor& processor);
    ~PresetBrowserOverlay() override;

    void openBrowser(bool focusSaveName = false);
    void closeBrowser();
    void updateThemeColors();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

    // ListBoxModel
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& e) override;
    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override;
    void selectedRowsChanged(int lastRowSelected) override;
    void returnKeyPressed(int lastRowSelected) override;

    std::function<void(const juce::File&)> onPresetLoadRequested;
    std::function<void()> onPresetStateChanged;

private:
    struct Entry
    {
        juce::File file;
        juce::String name;
        bool embedded = false;
        juce::int64 sizeBytes = 0;
        juce::Time modified;
    };

    void refreshList(bool preserveSelection = true);
    void applyFiltersAndSort(bool preserveSelection);
    void updateFilterButtonStyles();
    void loadSelectedRow();
    void saveFromBar();
    void deleteSelectedRow();
    void exportPresetDialog();
    void importPresetDialog();
    void showRowContextMenu(int row);
    static juce::String formatSize(juce::int64 bytes);

    juce::Rectangle<int> getCardBounds() const noexcept;

    AnatomyAudioProcessor& processor;
    std::unique_ptr<juce::FileChooser> fileChooser;

    std::vector<Entry> allEntries;
    std::vector<int> filteredIndices;
    int modeFilter = 0; // 0=ALL, 1=REF, 2=EMB
    int sortMode   = 0; // 0=Name, 1=Newest, 2=Oldest, 3=Size
    int countRef   = 0;
    int countEmb   = 0;
    juce::String statusMsg;
    bool statusIsError = false;

    // ヘッダー
    juce::TextEditor searchEditor;
    juce::TextButton clearSearchBtn { "x" };
    juce::TextButton folderBtn      { "FOLDER" };
    juce::TextButton importBtn      { "IMPORT..." };
    juce::TextButton closeBtn       { "X" };

    // フィルタバー
    juce::TextButton filterAllBtn { "ALL" };
    juce::TextButton filterRefBtn { "REF" };
    juce::TextButton filterEmbBtn { "EMB" };
    juce::ComboBox sortCombo;

    // リスト
    juce::ListBox listBox;

    // フッター (統合セーブ＋操作バー)
    juce::TextEditor nameEditor;
    juce::ComboBox saveModeCombo;
    juce::TextButton saveBtn   { "SAVE" };
    juce::TextButton exportBtn { "EXPORT" };
    juce::TextButton deleteBtn { "DELETE" };
    juce::TextButton loadBtn   { "LOAD" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetBrowserOverlay)
};
