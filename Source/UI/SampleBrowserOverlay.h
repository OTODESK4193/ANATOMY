// ==========================================
// File: SampleBrowserOverlay.h
// ANATOMY V1.3.4: 独自スマートサンプルブラウザ (オーバーレイモーダル)
// - 全レーン共通ライブラリ横断検索 & 自動 7 タグフィルタ
// - ワンクリック / 上下キー即試聴 (RT安全 AuditionPlayer)
// - 手動タグ上書きロック & 既存 RND ボタンとのタグ同期
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "../PluginProcessor.h"
#include "FolderMenuHelper.h"
#include "ColorPalette.h"
#include <vector>
#include <array>
#include <functional>
#include <memory>

class SampleBrowserOverlay final : public juce::Component,
                                   public juce::ListBoxModel,
                                   private juce::Timer
{
public:
    explicit SampleBrowserOverlay(AnatomyAudioProcessor& processor);
    ~SampleBrowserOverlay() override;

    // 指定レーン (1=Transient, 2=Tonal, 3=Layer) 用にブラウザを開く
    void openForLane(int laneIndex);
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

    // コールバック: (laneIndex, selectedFile)
    std::function<void(int, const juce::File&)> onSampleChosen;
    std::function<void()> onLibraryUpdated;

private:
    void timerCallback() override;
    void refreshFromLibrary(bool preserveSelection);
    void applyFiltersAndSort(bool preserveSelection);
    void updateTagButtonStyles();
    void updateSyncRndButtonText();
    void updateFolderComboItems();

    void auditionSelectedRow();
    void loadSelectedRow();
    void showRowContextMenu(int row, const juce::MouseEvent& e);
    void launchOsFileChooser();

    juce::Colour getLaneAccent() const noexcept;
    juce::String getLaneTitle() const noexcept;
    juce::Rectangle<int> getCardBounds() const noexcept;

    AnatomyAudioProcessor& processor;
    juce::AudioFormatManager formatManager;
    std::unique_ptr<juce::FileChooser> fileChooser;

    int activeLaneIndex = 1; // 1=Transient, 2=Tonal, 3=Layer
    uint32_t activeTagMask = SampleTag::None; // 0 = ALL, non-zero = bitmask (OR match)
    int selectedFolderFilterIdx = -1; // -1 = All active folders
    int sortMode = 0; // 0=Name, 1=Short->Long, 2=Long->Short, 3=Dark->Bright, 4=Bright->Dark
    bool autoPlayEnabled = true;
    bool keepOpenOnLoad = false;

    uint64_t lastSeenRevision = 0;
    int lastSeenAnalyzed = -1;
    bool lastSeenScanning = false;
    juce::String lastAuditionedPath;
    juce::String previewErrorText;
    int lastSelectionChangedRow = -1;
    juce::int64 lastSelectionChangedMs = 0;

    std::vector<SampleMetadata> allLaneSamples;
    std::vector<int> filteredIndices; // indices into allLaneSamples
    std::array<int, SampleTag::kNumTags> tagCounts{};
    int totalCountForCurrentFolder = 0;

    // --- ヘッダーUI ---
    juce::TextEditor searchEditor;
    juce::TextButton clearSearchBtn{ "x" };
    juce::ComboBox folderCombo;
    juce::TextButton addFolderBtn{ "+ FOLDER" };
    juce::TextButton osFileBtn{ "OS FILE..." };
    juce::TextButton closeBtn{ "X" };

    // --- タグフィルタバー ---
    juce::TextButton tagAllBtn{ "ALL" };
    std::array<juce::TextButton, SampleTag::kNumTags> tagBtns;
    juce::ComboBox sortCombo;

    // --- 仮想リスト ---
    juce::ListBox listBox;

    // --- フッターUI ---
    juce::TextButton rescanBtn{ "RESCAN" };
    juce::TextButton playBtn{ "PLAY" };
    juce::TextButton stopBtn{ "STOP" };
    juce::ToggleButton autoPlayToggle{ "AUTO" };
    juce::Slider volSlider;
    juce::TextButton syncRndBtn{ "RND: ALL" };
    juce::ToggleButton keepOpenToggle{ "KEEP" };
    juce::TextButton loadBtn{ "LOAD" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleBrowserOverlay)
};
