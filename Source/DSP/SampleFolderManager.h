#pragma once

#include <juce_core/juce_core.h>
#include <vector>
#include <array>
#include <atomic>
#include <algorithm>
#include <random>

/**
 * SampleFolderEntry
 * レーンごとに複数登録できる参照フォルダのエントリ定義。
 */
struct SampleFolderEntry
{
    juce::String path;
    bool enabled = true;
    bool includeSubfolders = true;
    int cachedFileCount = 0;
};

/**
 * SampleFolderManager (V1.3.1+)
 *
 * Transient (lane 1) / Tonal (lane 2) / Layer (lane 3) ごとに
 * 複数参照フォルダをグローバル JSON (%APPDATA%/OTODESK/ANATOMY/SampleFolders.json) へ永続記憶し、
 * バックグラウンドスレッドでファイル一覧をキャッシュして O(1) でシャッフルバッグ Random 抽選を行う。
 */
class SampleFolderManager final : private juce::Thread
{
public:
    static constexpr int kNumManagedLanes = 3; // slot 0=Transient(1), 1=Tonal(2), 2=Layer(3)
    static constexpr int kMaxFilesPerFolder = 20000;
    static constexpr size_t kMaxHistorySize = 32;

    SampleFolderManager()
        : juce::Thread("AnatomySampleFolderScanner")
    {
        loadFromDisk();
        startThread(juce::Thread::Priority::low);
        for (int s = 0; s < kNumManagedLanes; ++s)
            requestScanSlot(s);
    }

    ~SampleFolderManager() override
    {
        signalThreadShouldExit();
        notify();
        stopThread(3000);
    }

    static int laneToSlot(int laneIndex) noexcept
    {
        if (laneIndex >= 1 && laneIndex <= 3) return laneIndex - 1;
        return -1;
    }

    static juce::File getConfigFile()
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("OTODESK")
            .getChildFile("ANATOMY")
            .getChildFile("SampleFolders.json");
    }

    // 登録フォルダのコピーを安全に取得
    std::vector<SampleFolderEntry> getFolders(int laneIndex) const
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return {};
        const juce::ScopedLock sl(dataLock);
        return lanes[(size_t)slot].folders;
    }

    int getFolderCount(int laneIndex) const
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return 0;
        const juce::ScopedLock sl(dataLock);
        return static_cast<int>(lanes[(size_t)slot].folders.size());
    }

    int getActiveFolderCount(int laneIndex) const
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return 0;
        const juce::ScopedLock sl(dataLock);
        int count = 0;
        for (const auto& f : lanes[(size_t)slot].folders)
            if (f.enabled) ++count;
        return count;
    }

    int getTotalCachedFileCount(int laneIndex) const
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return 0;
        const juce::ScopedLock sl(dataLock);
        return static_cast<int>(lanes[(size_t)slot].cachedFiles.size());
    }

    bool isScanning(int laneIndex) const noexcept
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return false;
        return slotScanning[(size_t)slot].load(std::memory_order_acquire);
    }

    // フォルダを追加（重複パスは無視して有効化）
    bool addFolder(int laneIndex, const juce::File& dir, bool includeSubfolders = true)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0 || !dir.isDirectory()) return false;

        const juce::String normPath = dir.getFullPathName();
        {
            const juce::ScopedLock sl(dataLock);
            auto& folders = lanes[(size_t)slot].folders;
            for (auto& existing : folders)
            {
                if (existing.path.equalsIgnoreCase(normPath))
                {
                    existing.enabled = true;
                    saveToDiskLocked();
                    requestScanSlot(slot);
                    return false;
                }
            }
            SampleFolderEntry entry;
            entry.path = normPath;
            entry.enabled = true;
            entry.includeSubfolders = includeSubfolders;
            entry.cachedFileCount = 0;
            folders.push_back(std::move(entry));
            saveToDiskLocked();
        }
        requestScanSlot(slot);
        return true;
    }

    void removeFolder(int laneIndex, int folderIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return;
        {
            const juce::ScopedLock sl(dataLock);
            auto& folders = lanes[(size_t)slot].folders;
            if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
            folders.erase(folders.begin() + folderIndex);
            saveToDiskLocked();
        }
        requestScanSlot(slot);
    }

    void clearFolders(int laneIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return;
        {
            const juce::ScopedLock sl(dataLock);
            lanes[(size_t)slot].folders.clear();
            lanes[(size_t)slot].cachedFiles.clear();
            lanes[(size_t)slot].shuffleBag.clear();
            lanes[(size_t)slot].shufflePos = 0;
            saveToDiskLocked();
        }
    }

    void toggleFolderEnabled(int laneIndex, int folderIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return;
        {
            const juce::ScopedLock sl(dataLock);
            auto& folders = lanes[(size_t)slot].folders;
            if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
            folders[(size_t)folderIndex].enabled = !folders[(size_t)folderIndex].enabled;
            saveToDiskLocked();
        }
        requestScanSlot(slot);
    }

    void toggleIncludeSubfolders(int laneIndex, int folderIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return;
        {
            const juce::ScopedLock sl(dataLock);
            auto& folders = lanes[(size_t)slot].folders;
            if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
            folders[(size_t)folderIndex].includeSubfolders = !folders[(size_t)folderIndex].includeSubfolders;
            saveToDiskLocked();
        }
        requestScanSlot(slot);
    }

    void triggerRescan(int laneIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot >= 0) requestScanSlot(slot);
    }

    // 登録フォルダから重複回避シャッフルバッグでランダム抽選
    // 登録フォルダが無い場合は fallbackDir（直近フォルダ等）から抽選可能
    juce::File pickRandomFile(int laneIndex, const juce::File& currentFile, const juce::File& fallbackDir = {})
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return {};

        // 登録フォルダがあり、まだスキャン完了前（キャッシュ空）なら同期フォールバックで初回リスト取得
        bool needSyncScan = false;
        bool hasRegisteredFolders = false;
        {
            const juce::ScopedLock sl(dataLock);
            auto& state = lanes[(size_t)slot];
            for (const auto& f : state.folders)
                if (f.enabled) { hasRegisteredFolders = true; break; }
            if (hasRegisteredFolders && state.cachedFiles.empty())
                needSyncScan = true;
        }
        if (needSyncScan)
            scanSlotImmediate(slot);

        const juce::ScopedLock sl(dataLock);
        auto& state = lanes[(size_t)slot];

        if (!hasRegisteredFolders)
        {
            // フォールバック: 直近ファイルの親フォルダから抽選
            if (!fallbackDir.isDirectory()) return {};
            auto fallbackFiles = collectAudioFiles(fallbackDir, false, 4096);
            if (fallbackFiles.empty()) return {};

            juce::File picked;
            if (fallbackFiles.size() == 1)
            {
                picked = fallbackFiles[0];
            }
            else
            {
                std::uniform_int_distribution<size_t> dist(0, fallbackFiles.size() - 1);
                for (int tries = 0; tries < 8; ++tries)
                {
                    picked = fallbackFiles[dist(rng)];
                    if (picked != currentFile) break;
                }
            }
            pushHistoryLocked(state, currentFile, picked);
            return picked;
        }

        if (state.cachedFiles.empty())
            return {};

        // シャッフルバッグが空または末尾到達なら再シャッフル
        if (state.shuffleBag.size() != state.cachedFiles.size() || state.shufflePos >= state.shuffleBag.size())
        {
            rebuildShuffleBagLocked(state, currentFile);
        }

        // 削除されたファイル等をスキップしつつ 1 件取り出す
        const size_t total = state.shuffleBag.size();
        for (size_t attempt = 0; attempt < total; ++attempt)
        {
            if (state.shufflePos >= state.shuffleBag.size())
                rebuildShuffleBagLocked(state, currentFile);

            const size_t idx = state.shuffleBag[state.shufflePos++];
            if (idx >= state.cachedFiles.size()) continue;
            const juce::File candidate = state.cachedFiles[idx];
            if (!candidate.existsAsFile()) continue;
            if (total > 1 && candidate == currentFile && attempt + 1 < total)
                continue;

            pushHistoryLocked(state, currentFile, candidate);
            return candidate;
        }

        return {};
    }

    // ランダム抽選の 1 つ前のサンプルへ戻る (右クリック Undo 用)
    juce::File popPreviousHistoryFile(int laneIndex)
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return {};

        const juce::ScopedLock sl(dataLock);
        auto& history = lanes[(size_t)slot].history;
        while (!history.empty())
        {
            juce::File prev = history.back();
            history.pop_back();
            if (prev.existsAsFile())
                return prev;
        }
        return {};
    }

    bool hasHistory(int laneIndex) const
    {
        const int slot = laneToSlot(laneIndex);
        if (slot < 0) return false;
        const juce::ScopedLock sl(dataLock);
        return !lanes[(size_t)slot].history.empty();
    }

private:
    struct LaneFolderState
    {
        std::vector<SampleFolderEntry> folders;
        std::vector<juce::File> cachedFiles;
        std::vector<size_t> shuffleBag;
        size_t shufflePos = 0;
        std::vector<juce::File> history;
    };

    static bool isSupportedAudioExtension(const juce::String& extLower) noexcept
    {
        return extLower == ".wav" || extLower == ".aif" || extLower == ".aiff"
            || extLower == ".flac" || extLower == ".mp3";
    }

    std::vector<juce::File> collectAudioFiles(const juce::File& dir, bool recursive, int maxCount) const
    {
        std::vector<juce::File> result;
        if (!dir.isDirectory()) return result;

        int flags = juce::File::findFiles | juce::File::ignoreHiddenFiles;
        juce::RangedDirectoryIterator iter(dir, recursive, "*", flags);
        for (const auto& entry : iter)
        {
            if (threadShouldExit()) break;
            const juce::File f = entry.getFile();
            if (isSupportedAudioExtension(f.getFileExtension().toLowerCase()))
            {
                result.push_back(f);
                if (static_cast<int>(result.size()) >= maxCount)
                    break;
            }
        }
        return result;
    }

    void requestScanSlot(int slot)
    {
        if (slot < 0 || slot >= kNumManagedLanes) return;
        slotDirty[(size_t)slot].store(true, std::memory_order_release);
        notify();
    }

    void run() override
    {
        while (!threadShouldExit())
        {
            bool didWork = false;
            for (int slot = 0; slot < kNumManagedLanes; ++slot)
            {
                if (threadShouldExit()) return;
                if (slotDirty[(size_t)slot].exchange(false, std::memory_order_acq_rel))
                {
                    didWork = true;
                    scanSlotImmediate(slot);
                }
            }
            if (!didWork)
                wait(500);
        }
    }

    void scanSlotImmediate(int slot)
    {
        slotScanning[(size_t)slot].store(true, std::memory_order_release);

        std::vector<SampleFolderEntry> snapshot;
        {
            const juce::ScopedLock sl(dataLock);
            snapshot = lanes[(size_t)slot].folders;
        }

        std::vector<juce::File> combined;
        std::vector<int> counts(snapshot.size(), 0);

        for (size_t i = 0; i < snapshot.size(); ++i)
        {
            if (threadShouldExit()) break;
            const juce::File dir(snapshot[i].path);
            auto files = collectAudioFiles(dir, snapshot[i].includeSubfolders, kMaxFilesPerFolder);
            counts[i] = static_cast<int>(files.size());
            if (snapshot[i].enabled)
            {
                combined.insert(combined.end(), files.begin(), files.end());
            }
        }

        if (!threadShouldExit())
        {
            const juce::ScopedLock sl(dataLock);
            auto& state = lanes[(size_t)slot];
            // フォルダ配列数が変わっていなければカウントを更新
            for (size_t i = 0; i < state.folders.size() && i < counts.size(); ++i)
            {
                if (state.folders[i].path == snapshot[i].path)
                    state.folders[i].cachedFileCount = counts[i];
            }
            state.cachedFiles = std::move(combined);
            state.shuffleBag.clear();
            state.shufflePos = 0;
        }

        slotScanning[(size_t)slot].store(false, std::memory_order_release);
    }

    void rebuildShuffleBagLocked(LaneFolderState& state, const juce::File& avoidFirst)
    {
        const size_t n = state.cachedFiles.size();
        state.shuffleBag.resize(n);
        for (size_t i = 0; i < n; ++i) state.shuffleBag[i] = i;
        std::shuffle(state.shuffleBag.begin(), state.shuffleBag.end(), rng);
        state.shufflePos = 0;

        if (n > 1 && avoidFirst.existsAsFile() && state.cachedFiles[state.shuffleBag[0]] == avoidFirst)
        {
            std::swap(state.shuffleBag[0], state.shuffleBag[n - 1]);
        }
    }

    void pushHistoryLocked(LaneFolderState& state, const juce::File& previousFile, const juce::File& nextFile)
    {
        if (previousFile.existsAsFile() && previousFile != nextFile)
        {
            if (state.history.empty() || state.history.back() != previousFile)
            {
                state.history.push_back(previousFile);
                if (state.history.size() > kMaxHistorySize)
                    state.history.erase(state.history.begin());
            }
        }
    }

    void loadFromDisk()
    {
        const juce::File cfg = getConfigFile();
        if (!cfg.existsAsFile()) return;

        const juce::var parsed = juce::JSON::parse(cfg);
        if (!parsed.isObject()) return;

        const char* keys[kNumManagedLanes] = { "transient", "tonal", "layer" };
        const juce::ScopedLock sl(dataLock);

        for (int s = 0; s < kNumManagedLanes; ++s)
        {
            lanes[(size_t)s].folders.clear();
            const juce::var arrVar = parsed.getProperty(keys[s], juce::var());
            if (auto* arr = arrVar.getArray())
            {
                for (const auto& item : *arr)
                {
                    if (!item.isObject()) continue;
                    SampleFolderEntry e;
                    e.path = item.getProperty("path", "").toString();
                    e.enabled = static_cast<bool>(item.getProperty("enabled", true));
                    e.includeSubfolders = static_cast<bool>(item.getProperty("includeSubfolders", true));
                    if (e.path.isNotEmpty())
                        lanes[(size_t)s].folders.push_back(std::move(e));
                }
            }
        }
    }

    void saveToDiskLocked() const
    {
        const juce::File cfg = getConfigFile();
        cfg.getParentDirectory().createDirectory();

        auto root = new juce::DynamicObject();
        root->setProperty("version", 1);

        const char* keys[kNumManagedLanes] = { "transient", "tonal", "layer" };
        for (int s = 0; s < kNumManagedLanes; ++s)
        {
            juce::Array<juce::var> arr;
            for (const auto& f : lanes[(size_t)s].folders)
            {
                auto obj = new juce::DynamicObject();
                obj->setProperty("path", f.path);
                obj->setProperty("enabled", f.enabled);
                obj->setProperty("includeSubfolders", f.includeSubfolders);
                arr.add(juce::var(obj));
            }
            root->setProperty(keys[s], arr);
        }

        const juce::String jsonText = juce::JSON::toString(juce::var(root), false);
        cfg.replaceWithText(jsonText);
    }

    mutable juce::CriticalSection dataLock;
    std::array<LaneFolderState, kNumManagedLanes> lanes;
    std::array<std::atomic<bool>, kNumManagedLanes> slotDirty{ { false, false, false } };
    std::array<std::atomic<bool>, kNumManagedLanes> slotScanning{ { false, false, false } };
    std::mt19937 rng{ std::random_device{}() };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SampleFolderManager)
};
