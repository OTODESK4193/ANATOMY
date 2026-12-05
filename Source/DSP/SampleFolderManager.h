#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "SampleTagAnalyzer.h"
#include <vector>
#include <array>
#include <unordered_map>
#include <atomic>
#include <random>

/**
 * SampleFolderEntry (V1.3.4 Shared Library Edition)
 * 全レーン共通の登録フォルダエントリ。レーン別の有効/無効を独立管理する。
 */
struct SampleFolderEntry
{
    juce::String path;
    bool includeSubfolders = true;
    std::array<bool, 3> laneEnabled = { true, true, true }; // 0=Transient, 1=Tonal, 2=Layer
    int cachedFileCount = 0;

    bool isEnabledForLane(int laneIndex) const noexcept
    {
        if (laneIndex >= 1 && laneIndex <= 3)
            return laneEnabled[static_cast<size_t>(laneIndex - 1)];
        return true;
    }
};

/**
 * SampleFolderManager (V1.3.4 Shared Library + Background Auto-Tagging Edition)
 *
 * - Transient / Tonal / Layer 共通の参照フォルダライブラリを JSON で永続記憶
 * - バックグラウンド低優先度スレッドで全サンプルを音響解析＆マルチラベル 7 タグ付け
 * - %APPDATA%/OTODESK/ANATOMY/SampleTagsCache.json へ解析結果を差分キャッシュ（再起動時 0ms 復元）
 * - レーン別のタグフィルタ連動シャッフルバッグ Random ＆ 履歴 Undo
 */
class SampleFolderManager final : private juce::Thread
{
public:
    static constexpr int kNumManagedLanes = 3; // slot 0=Transient(1), 1=Tonal(2), 2=Layer(3)
    static constexpr int kMaxFilesPerFolder = 20000;
    static constexpr size_t kMaxHistorySize = 32;

    SampleFolderManager();
    ~SampleFolderManager() override;

    static int laneToSlot(int laneIndex) noexcept
    {
        return (laneIndex >= 1 && laneIndex <= 3) ? (laneIndex - 1) : -1;
    }

    static juce::File getConfigFile();
    static juce::File getTagCacheFile();

    // --- フォルダ管理 (全レーン共通プール + レーン別有効フラグ) ---
    std::vector<SampleFolderEntry> getFolders() const;
    int getFolderCount() const;
    int getActiveFolderCount(int laneIndex) const;
    int getTotalCachedFileCount(int laneIndex) const;

    bool addFolder(int laneIndex, const juce::File& dir, bool includeSubfolders = true);
    void removeFolder(int folderIndex);
    void clearAllFolders();
    void toggleFolderEnabledForLane(int laneIndex, int folderIndex);
    void toggleIncludeSubfolders(int folderIndex);
    void triggerRescanAll(bool forceReanalyzeTags = false);

    // --- タグライブラリ取得 & 手動タグ上書き ---
    std::vector<SampleMetadata> getSamplesForLane(int laneIndex, bool includeDisabledFolders = false) const;
    uint64_t getDataRevision() const noexcept { return dataRevision.load(std::memory_order_acquire); }

    bool isScanning() const noexcept { return scanning.load(std::memory_order_acquire); }
    int getTotalLibraryFileCount() const noexcept { return totalFilesCount.load(std::memory_order_acquire); }
    int getAnalyzedFileCount() const noexcept { return analyzedFilesCount.load(std::memory_order_acquire); }

    void setManualTagMask(const juce::String& fullPath, uint32_t newMask);
    void toggleManualTagBit(const juce::String& fullPath, uint32_t bit);
    void resetAutoTagForFile(const juce::String& fullPath);

    // --- RND タグ連動フィルタ管理 (laneIndex: 1..3, 0 = All Tags) ---
    uint32_t getRandomTagMask(int laneIndex) const noexcept;
    void setRandomTagMask(int laneIndex, uint32_t tagMask);
    void toggleRandomTagBit(int laneIndex, uint32_t bit);

    // --- シャッフルバッグ Random 抽選 & 履歴 Undo ---
    juce::File pickRandomFile(int laneIndex, const juce::File& currentFile, const juce::File& fallbackDir = {});
    juce::File popPreviousHistoryFile(int laneIndex);
    bool hasHistory(int laneIndex) const;

private:
    struct CachedTagRecord
    {
        juce::int64 fileSize = 0;
        juce::int64 modTimeMs = 0;
        uint32_t tagMask = SampleTag::None;
        float durationSec = 0.0f;
        float brightness = 0.5f;
        float lowRatio = 0.0f;
        float harmonicity = 0.0f;
        bool userLocked = false;
    };

    struct LaneRandomState
    {
        std::vector<juce::File> shuffleBag;
        size_t shufflePos = 0;
        uint64_t bagRevision = 0;
        uint32_t bagTagMask = 0;
        std::vector<juce::File> history;
    };

    static bool isSupportedAudioExtension(const juce::String& extLower) noexcept;
    std::vector<juce::File> collectAudioFiles(const juce::File& dir, bool recursive, int maxCount) const;

    void run() override;
    void performEnumerationPass();
    void performTagAnalysisPass();

    void loadConfigFromDisk();
    void saveConfigToDiskLocked() const;
    void loadTagCacheFromDisk();
    void saveTagCacheToDisk();

    void rebuildShuffleBagLocked(int slot, uint32_t tagMask, const juce::File& avoidFirst);
    void pushHistoryLocked(int slot, const juce::File& previousFile, const juce::File& nextFile);

    mutable juce::CriticalSection dataLock;
    std::vector<SampleFolderEntry> folders;
    std::vector<SampleMetadata> library;
    std::unordered_map<std::string, CachedTagRecord> tagCache; // key = normalized lower path

    std::array<uint32_t, kNumManagedLanes> laneRandomTagMask = {
        SampleTag::Transient,
        SampleTag::Tonal | SampleTag::Bass,
        SampleTag::None
    };
    std::array<LaneRandomState, kNumManagedLanes> randomStates;

    std::atomic<bool> needsEnumeration{ false };
    std::atomic<bool> forceReanalyzeAll{ false };
    std::atomic<bool> scanning{ false };
    std::atomic<bool> cacheDirty{ false };
    std::atomic<int> totalFilesCount{ 0 };
    std::atomic<int> analyzedFilesCount{ 0 };
    std::atomic<uint64_t> dataRevision{ 1 };

    std::mt19937 rng{ std::random_device{}() };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleFolderManager)
};
