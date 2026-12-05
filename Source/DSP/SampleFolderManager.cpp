#include "SampleFolderManager.h"
#include "AudioFileLoader.h"
#include <algorithm>

namespace
{
    inline std::string makePathKey(const juce::String& path)
    {
        return path.toLowerCase().toStdString();
    }
}

SampleFolderManager::SampleFolderManager()
    : juce::Thread("AnatomySampleLibraryWorker")
{
    loadConfigFromDisk();
    loadTagCacheFromDisk();
    needsEnumeration.store(true, std::memory_order_release);
    startThread(juce::Thread::Priority::background);
}

SampleFolderManager::~SampleFolderManager()
{
    signalThreadShouldExit();
    notify();
    stopThread(3000);
    if (cacheDirty.exchange(false, std::memory_order_acq_rel))
        saveTagCacheToDisk();
}

juce::File SampleFolderManager::getConfigFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("OTODESK")
        .getChildFile("ANATOMY")
        .getChildFile("SampleFolders.json");
}

juce::File SampleFolderManager::getTagCacheFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("OTODESK")
        .getChildFile("ANATOMY")
        .getChildFile("SampleTagsCache.json");
}

bool SampleFolderManager::isSupportedAudioExtension(const juce::String& extLower) noexcept
{
    return extLower == ".wav" || extLower == ".aif" || extLower == ".aiff"
        || extLower == ".flac" || extLower == ".mp3";
}

std::vector<SampleFolderEntry> SampleFolderManager::getFolders() const
{
    const juce::ScopedLock sl(dataLock);
    return folders;
}

int SampleFolderManager::getFolderCount() const
{
    const juce::ScopedLock sl(dataLock);
    return static_cast<int>(folders.size());
}

int SampleFolderManager::getActiveFolderCount(int laneIndex) const
{
    const juce::ScopedLock sl(dataLock);
    int count = 0;
    for (const auto& f : folders)
        if (f.isEnabledForLane(laneIndex)) ++count;
    return count;
}

int SampleFolderManager::getTotalCachedFileCount(int laneIndex) const
{
    const juce::ScopedLock sl(dataLock);
    int count = 0;
    for (const auto& f : folders)
        if (f.isEnabledForLane(laneIndex)) count += f.cachedFileCount;
    return count;
}

bool SampleFolderManager::addFolder(int laneIndex, const juce::File& dir, bool includeSubfolders)
{
    if (!dir.isDirectory()) return false;
    const juce::String normPath = dir.getFullPathName();
    const int slot = laneToSlot(laneIndex);

    bool added = false;
    {
        const juce::ScopedLock sl(dataLock);
        bool found = false;
        for (auto& existing : folders)
        {
            if (existing.path.equalsIgnoreCase(normPath))
            {
                if (slot >= 0) existing.laneEnabled[static_cast<size_t>(slot)] = true;
                else existing.laneEnabled = { true, true, true };
                found = true;
                break;
            }
        }
        if (!found)
        {
            SampleFolderEntry entry;
            entry.path = normPath;
            entry.includeSubfolders = includeSubfolders;
            entry.laneEnabled = { true, true, true }; // 全レーン共通ライブラリとして有効登録
            entry.cachedFileCount = 0;
            folders.push_back(std::move(entry));
            added = true;
        }
        saveConfigToDiskLocked();
    }

    needsEnumeration.store(true, std::memory_order_release);
    notify();
    return added;
}

void SampleFolderManager::removeFolder(int folderIndex)
{
    {
        const juce::ScopedLock sl(dataLock);
        if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
        folders.erase(folders.begin() + folderIndex);
        saveConfigToDiskLocked();
    }
    needsEnumeration.store(true, std::memory_order_release);
    notify();
}

void SampleFolderManager::clearAllFolders()
{
    {
        const juce::ScopedLock sl(dataLock);
        folders.clear();
        library.clear();
        for (auto& rs : randomStates)
        {
            rs.shuffleBag.clear();
            rs.shufflePos = 0;
        }
        saveConfigToDiskLocked();
    }
    totalFilesCount.store(0, std::memory_order_release);
    analyzedFilesCount.store(0, std::memory_order_release);
    dataRevision.fetch_add(1, std::memory_order_release);
}

void SampleFolderManager::toggleFolderEnabledForLane(int laneIndex, int folderIndex)
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return;

    {
        const juce::ScopedLock sl(dataLock);
        if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
        auto& flag = folders[static_cast<size_t>(folderIndex)].laneEnabled[static_cast<size_t>(slot)];
        flag = !flag;
        saveConfigToDiskLocked();
    }
    dataRevision.fetch_add(1, std::memory_order_release);
}

void SampleFolderManager::toggleIncludeSubfolders(int folderIndex)
{
    {
        const juce::ScopedLock sl(dataLock);
        if (folderIndex < 0 || folderIndex >= static_cast<int>(folders.size())) return;
        folders[static_cast<size_t>(folderIndex)].includeSubfolders =
            !folders[static_cast<size_t>(folderIndex)].includeSubfolders;
        saveConfigToDiskLocked();
    }
    needsEnumeration.store(true, std::memory_order_release);
    notify();
}

void SampleFolderManager::triggerRescanAll(bool forceReanalyzeTags)
{
    if (forceReanalyzeTags)
        forceReanalyzeAll.store(true, std::memory_order_release);
    needsEnumeration.store(true, std::memory_order_release);
    notify();
}

std::vector<SampleMetadata> SampleFolderManager::getSamplesForLane(int laneIndex, bool includeDisabledFolders) const
{
    const juce::ScopedLock sl(dataLock);
    std::vector<SampleMetadata> result;
    result.reserve(library.size());

    for (const auto& s : library)
    {
        if (includeDisabledFolders)
        {
            result.push_back(s);
            continue;
        }
        if (s.folderIndex >= 0 && s.folderIndex < static_cast<int>(folders.size()))
        {
            if (folders[static_cast<size_t>(s.folderIndex)].isEnabledForLane(laneIndex))
                result.push_back(s);
        }
    }
    return result;
}

void SampleFolderManager::setManualTagMask(const juce::String& fullPath, uint32_t newMask)
{
    const std::string key = makePathKey(fullPath);
    {
        const juce::ScopedLock sl(dataLock);
        for (auto& s : library)
        {
            if (s.fullPath.equalsIgnoreCase(fullPath))
            {
                s.tagMask = newMask;
                s.userLocked = true;
                s.analyzed = true;

                auto& rec = tagCache[key];
                rec.fileSize    = s.fileSize;
                rec.modTimeMs   = s.modTimeMs;
                rec.tagMask     = s.tagMask;
                rec.durationSec = s.durationSec;
                rec.brightness  = s.brightness;
                rec.lowRatio    = s.lowRatio;
                rec.harmonicity = s.harmonicity;
                rec.userLocked  = true;
                break;
            }
        }
    }
    cacheDirty.store(true, std::memory_order_release);
    dataRevision.fetch_add(1, std::memory_order_release);
    notify();
}

void SampleFolderManager::toggleManualTagBit(const juce::String& fullPath, uint32_t bit)
{
    uint32_t cur = SampleTag::None;
    {
        const juce::ScopedLock sl(dataLock);
        for (const auto& s : library)
        {
            if (s.fullPath.equalsIgnoreCase(fullPath))
            {
                cur = s.tagMask;
                break;
            }
        }
    }
    uint32_t next = cur ^ bit;
    if (next == SampleTag::None) next = bit; // 最低1タグ維持
    setManualTagMask(fullPath, next);
}

void SampleFolderManager::resetAutoTagForFile(const juce::String& fullPath)
{
    const std::string key = makePathKey(fullPath);
    {
        const juce::ScopedLock sl(dataLock);
        tagCache.erase(key);
        for (auto& s : library)
        {
            if (s.fullPath.equalsIgnoreCase(fullPath))
            {
                s.userLocked = false;
                s.analyzed = false;
                break;
            }
        }
    }
    cacheDirty.store(true, std::memory_order_release);
    dataRevision.fetch_add(1, std::memory_order_release);
    notify();
}

uint32_t SampleFolderManager::getRandomTagMask(int laneIndex) const noexcept
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return SampleTag::None;
    const juce::ScopedLock sl(dataLock);
    return laneRandomTagMask[static_cast<size_t>(slot)];
}

void SampleFolderManager::setRandomTagMask(int laneIndex, uint32_t tagMask)
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return;
    {
        const juce::ScopedLock sl(dataLock);
        laneRandomTagMask[static_cast<size_t>(slot)] = tagMask;
        randomStates[static_cast<size_t>(slot)].shuffleBag.clear();
        randomStates[static_cast<size_t>(slot)].shufflePos = 0;
        saveConfigToDiskLocked();
    }
    dataRevision.fetch_add(1, std::memory_order_release);
}

void SampleFolderManager::toggleRandomTagBit(int laneIndex, uint32_t bit)
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return;
    {
        const juce::ScopedLock sl(dataLock);
        auto& mask = laneRandomTagMask[static_cast<size_t>(slot)];
        if (bit == SampleTag::None) mask = SampleTag::None;
        else mask ^= bit;
        randomStates[static_cast<size_t>(slot)].shuffleBag.clear();
        randomStates[static_cast<size_t>(slot)].shufflePos = 0;
        saveConfigToDiskLocked();
    }
    dataRevision.fetch_add(1, std::memory_order_release);
}

juce::File SampleFolderManager::pickRandomFile(int laneIndex, const juce::File& currentFile, const juce::File& fallbackDir)
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return {};

    bool hasActiveFolders = false;
    bool needSyncEnum = false;
    {
        const juce::ScopedLock sl(dataLock);
        for (const auto& f : folders)
            if (f.isEnabledForLane(laneIndex)) { hasActiveFolders = true; break; }
        if (hasActiveFolders && library.empty())
            needSyncEnum = true;
    }

    if (needSyncEnum)
        performEnumerationPass();

    const juce::ScopedLock sl(dataLock);

    if (!hasActiveFolders)
    {
        if (!fallbackDir.isDirectory()) return {};
        auto fallbackFiles = collectAudioFiles(fallbackDir, false, 4096);
        if (fallbackFiles.empty()) return {};

        juce::File picked = fallbackFiles[0];
        if (fallbackFiles.size() > 1)
        {
            std::uniform_int_distribution<size_t> dist(0, fallbackFiles.size() - 1);
            for (int tries = 0; tries < 8; ++tries)
            {
                picked = fallbackFiles[dist(rng)];
                if (picked != currentFile) break;
            }
        }
        pushHistoryLocked(slot, currentFile, picked);
        return picked;
    }

    const uint64_t rev = dataRevision.load(std::memory_order_acquire);
    const uint32_t mask = laneRandomTagMask[static_cast<size_t>(slot)];
    auto& rs = randomStates[static_cast<size_t>(slot)];

    if (rs.shuffleBag.empty() || rs.shufflePos >= rs.shuffleBag.size()
        || rs.bagRevision != rev || rs.bagTagMask != mask)
    {
        rebuildShuffleBagLocked(slot, mask, currentFile);
    }

    const size_t total = rs.shuffleBag.size();
    for (size_t attempt = 0; attempt < total; ++attempt)
    {
        if (rs.shufflePos >= rs.shuffleBag.size())
            rebuildShuffleBagLocked(slot, mask, currentFile);
        if (rs.shuffleBag.empty()) break;

        const juce::File candidate = rs.shuffleBag[rs.shufflePos++];
        if (!candidate.existsAsFile()) continue;
        if (total > 1 && candidate == currentFile && attempt + 1 < total)
            continue;

        pushHistoryLocked(slot, currentFile, candidate);
        return candidate;
    }

    return {};
}

juce::File SampleFolderManager::popPreviousHistoryFile(int laneIndex)
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return {};

    const juce::ScopedLock sl(dataLock);
    auto& history = randomStates[static_cast<size_t>(slot)].history;
    while (!history.empty())
    {
        juce::File prev = history.back();
        history.pop_back();
        if (prev.existsAsFile())
            return prev;
    }
    return {};
}

bool SampleFolderManager::hasHistory(int laneIndex) const
{
    const int slot = laneToSlot(laneIndex);
    if (slot < 0) return false;
    const juce::ScopedLock sl(dataLock);
    return !randomStates[static_cast<size_t>(slot)].history.empty();
}

void SampleFolderManager::rebuildShuffleBagLocked(int slot, uint32_t tagMask, const juce::File& avoidFirst)
{
    const int laneIndex = slot + 1;
    auto& rs = randomStates[static_cast<size_t>(slot)];
    rs.shuffleBag.clear();
    rs.shufflePos = 0;
    rs.bagRevision = dataRevision.load(std::memory_order_acquire);
    rs.bagTagMask = tagMask;

    // 1. 指定タグに一致するファイルを優先収集
    for (const auto& s : library)
    {
        if (s.folderIndex < 0 || s.folderIndex >= static_cast<int>(folders.size())) continue;
        if (!folders[static_cast<size_t>(s.folderIndex)].isEnabledForLane(laneIndex)) continue;

        if (tagMask == SampleTag::None || (s.tagMask & tagMask) != 0u)
            rs.shuffleBag.emplace_back(s.fullPath);
    }

    // 2. 指定タグの一致が 0 件 (解析前や該当なし) の場合は有効フォルダ全体へスマートフォールバック
    if (rs.shuffleBag.empty() && tagMask != SampleTag::None)
    {
        for (const auto& s : library)
        {
            if (s.folderIndex < 0 || s.folderIndex >= static_cast<int>(folders.size())) continue;
            if (!folders[static_cast<size_t>(s.folderIndex)].isEnabledForLane(laneIndex)) continue;
            rs.shuffleBag.emplace_back(s.fullPath);
        }
    }

    std::shuffle(rs.shuffleBag.begin(), rs.shuffleBag.end(), rng);
    if (rs.shuffleBag.size() > 1 && avoidFirst.existsAsFile() && rs.shuffleBag[0] == avoidFirst)
        std::swap(rs.shuffleBag[0], rs.shuffleBag.back());
}

void SampleFolderManager::pushHistoryLocked(int slot, const juce::File& previousFile, const juce::File& nextFile)
{
    if (previousFile.existsAsFile() && previousFile != nextFile)
    {
        auto& history = randomStates[static_cast<size_t>(slot)].history;
        if (history.empty() || history.back() != previousFile)
        {
            history.push_back(previousFile);
            if (history.size() > kMaxHistorySize)
                history.erase(history.begin());
        }
    }
}

std::vector<juce::File> SampleFolderManager::collectAudioFiles(const juce::File& dir, bool recursive, int maxCount) const
{
    std::vector<juce::File> result;
    if (!dir.isDirectory()) return result;

    const int flags = juce::File::findFiles | juce::File::ignoreHiddenFiles;
    juce::RangedDirectoryIterator iter(dir, recursive, "*", flags);
    for (const auto& entry : iter)
    {
        if (threadShouldExit()) break;
        const juce::File f = entry.getFile();
        if (AudioFileLoader::isIgnoredSystemAudioFile(f))
            continue;
        if (isSupportedAudioExtension(f.getFileExtension().toLowerCase()) && f.getSize() > 0)
        {
            result.push_back(f);
            if (static_cast<int>(result.size()) >= maxCount)
                break;
        }
    }
    return result;
}

void SampleFolderManager::run()
{
    while (!threadShouldExit())
    {
        if (needsEnumeration.exchange(false, std::memory_order_acq_rel))
        {
            performEnumerationPass();
            if (threadShouldExit()) break;
        }

        performTagAnalysisPass();

        if (cacheDirty.exchange(false, std::memory_order_acq_rel))
            saveTagCacheToDisk();

        if (!needsEnumeration.load(std::memory_order_acquire))
            wait(500);
    }
}

void SampleFolderManager::performEnumerationPass()
{
    scanning.store(true, std::memory_order_release);
    const bool forceReanalyze = forceReanalyzeAll.exchange(false, std::memory_order_acq_rel);

    std::vector<SampleFolderEntry> folderSnap;
    {
        const juce::ScopedLock sl(dataLock);
        folderSnap = folders;
    }

    std::vector<SampleMetadata> newLib;
    std::vector<int> counts(folderSnap.size(), 0);
    std::unordered_map<std::string, bool> seenPaths;

    int alreadyAnalyzed = 0;
    {
        const juce::ScopedLock sl(dataLock);
        for (size_t fi = 0; fi < folderSnap.size(); ++fi)
        {
            if (threadShouldExit()) break;
            // ディスク走査はロック外で行う
            dataLock.exit();
            auto files = collectAudioFiles(juce::File(folderSnap[fi].path),
                                           folderSnap[fi].includeSubfolders,
                                           kMaxFilesPerFolder);
            dataLock.enter();

            counts[fi] = static_cast<int>(files.size());
            for (const auto& f : files)
            {
                const juce::String fullPath = f.getFullPathName();
                const std::string key = makePathKey(fullPath);
                if (seenPaths.find(key) != seenPaths.end())
                    continue;
                seenPaths[key] = true;

                SampleMetadata meta;
                meta.fullPath    = fullPath;
                meta.fileName    = f.getFileName();
                meta.folderName  = f.getParentDirectory().getFileName();
                meta.folderIndex = static_cast<int>(fi);
                meta.fileSize    = f.getSize();
                meta.modTimeMs   = f.getLastModificationTime().toMilliseconds();

                auto it = tagCache.find(key);
                if (it != tagCache.end())
                {
                    const auto& rec = it->second;
                    const bool unchanged = (rec.fileSize == meta.fileSize && rec.modTimeMs == meta.modTimeMs);
                    if (rec.userLocked || (!forceReanalyze && unchanged))
                    {
                        meta.tagMask     = rec.tagMask;
                        meta.durationSec = rec.durationSec;
                        meta.brightness  = rec.brightness;
                        meta.lowRatio    = rec.lowRatio;
                        meta.harmonicity = rec.harmonicity;
                        meta.userLocked  = rec.userLocked;
                        meta.analyzed    = true;
                        ++alreadyAnalyzed;
                    }
                }

                newLib.push_back(std::move(meta));
            }
        }

        if (!threadShouldExit())
        {
            // 自然順ソート（ブラウザ表示の見やすさ）
            std::sort(newLib.begin(), newLib.end(), [](const SampleMetadata& a, const SampleMetadata& b) {
                return a.fileName.compareNatural(b.fileName) < 0;
            });

            for (size_t fi = 0; fi < folders.size() && fi < counts.size(); ++fi)
                if (folders[fi].path == folderSnap[fi].path)
                    folders[fi].cachedFileCount = counts[fi];

            library = std::move(newLib);
            totalFilesCount.store(static_cast<int>(library.size()), std::memory_order_release);
            analyzedFilesCount.store(alreadyAnalyzed, std::memory_order_release);
            dataRevision.fetch_add(1, std::memory_order_release);
        }
    }

    if (alreadyAnalyzed >= totalFilesCount.load(std::memory_order_acquire))
        scanning.store(false, std::memory_order_release);
}

void SampleFolderManager::performTagAnalysisPass()
{
    // 未解析エントリのリストを収集
    std::vector<juce::String> pendingPaths;
    int doneCount = 0;
    {
        const juce::ScopedLock sl(dataLock);
        for (const auto& s : library)
        {
            if (s.analyzed) ++doneCount;
            else pendingPaths.push_back(s.fullPath);
        }
    }

    analyzedFilesCount.store(doneCount, std::memory_order_release);
    if (pendingPaths.empty())
    {
        scanning.store(false, std::memory_order_release);
        return;
    }

    scanning.store(true, std::memory_order_release);

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    int batchSinceSave = 0;
    for (const auto& path : pendingPaths)
    {
        if (threadShouldExit() || needsEnumeration.load(std::memory_order_acquire))
            return;

        SampleMetadata analyzedMeta;
        const bool ok = SampleTagAnalyzer::analyzeFile(juce::File(path), fm, analyzedMeta);
        const std::string key = makePathKey(path);

        {
            const juce::ScopedLock sl(dataLock);
            for (auto& s : library)
            {
                if (s.fullPath.equalsIgnoreCase(path))
                {
                    if (!s.userLocked)
                    {
                        if (ok)
                        {
                            s.tagMask     = analyzedMeta.tagMask;
                            s.durationSec = analyzedMeta.durationSec;
                            s.brightness  = analyzedMeta.brightness;
                            s.lowRatio    = analyzedMeta.lowRatio;
                            s.harmonicity = analyzedMeta.harmonicity;
                        }
                        s.analyzed = true;

                        auto& rec = tagCache[key];
                        rec.fileSize    = s.fileSize;
                        rec.modTimeMs   = s.modTimeMs;
                        rec.tagMask     = s.tagMask;
                        rec.durationSec = s.durationSec;
                        rec.brightness  = s.brightness;
                        rec.lowRatio    = s.lowRatio;
                        rec.harmonicity = s.harmonicity;
                        rec.userLocked  = s.userLocked;
                    }
                    else
                    {
                        s.analyzed = true;
                    }
                    break;
                }
            }
        }

        ++doneCount;
        analyzedFilesCount.store(doneCount, std::memory_order_release);
        cacheDirty.store(true, std::memory_order_release);
        ++batchSinceSave;

        // UI リストを軽快に更新 (12件ごと)
        if ((batchSinceSave % 12) == 0)
            dataRevision.fetch_add(1, std::memory_order_release);

        // 定期キャッシュ保存 (60件ごと -> 途中終了しても再利用可)
        if (batchSinceSave >= 60)
        {
            saveTagCacheToDisk();
            cacheDirty.store(false, std::memory_order_release);
            batchSinceSave = 0;
        }

        // DAW オーディオスレッドに CPU を確実に譲る
        juce::Thread::yield();
    }

    dataRevision.fetch_add(1, std::memory_order_release);
    scanning.store(false, std::memory_order_release);
}

void SampleFolderManager::loadConfigFromDisk()
{
    const juce::File cfg = getConfigFile();
    if (!cfg.existsAsFile()) return;

    const juce::var parsed = juce::JSON::parse(cfg);
    if (!parsed.isObject()) return;

    const int ver = static_cast<int>(parsed.getProperty("version", 1));
    const juce::ScopedLock sl(dataLock);
    folders.clear();

    if (ver >= 2)
    {
        // V2: 全レーン共通ライブラリ形式
        if (auto* arr = parsed.getProperty("folders", juce::var()).getArray())
        {
            for (const auto& item : *arr)
            {
                if (!item.isObject()) continue;
                SampleFolderEntry e;
                e.path = item.getProperty("path", "").toString();
                e.includeSubfolders = static_cast<bool>(item.getProperty("includeSubfolders", true));
                e.laneEnabled[0] = static_cast<bool>(item.getProperty("enTrans", true));
                e.laneEnabled[1] = static_cast<bool>(item.getProperty("enTonal", true));
                e.laneEnabled[2] = static_cast<bool>(item.getProperty("enLayer", true));
                if (e.path.isNotEmpty())
                    folders.push_back(std::move(e));
            }
        }
        if (auto* rObj = parsed.getProperty("randomTagMasks", juce::var()).getDynamicObject())
        {
            laneRandomTagMask[0] = static_cast<uint32_t>(static_cast<int>(rObj->getProperty("transient")));
            laneRandomTagMask[1] = static_cast<uint32_t>(static_cast<int>(rObj->getProperty("tonal")));
            laneRandomTagMask[2] = static_cast<uint32_t>(static_cast<int>(rObj->getProperty("layer")));
        }
    }
    else
    {
        // V1 -> V2 自動マイグレーション: レーン別配列を重複統合して共通ライブラリ化
        const char* keys[3] = { "transient", "tonal", "layer" };
        for (int s = 0; s < 3; ++s)
        {
            if (auto* arr = parsed.getProperty(keys[s], juce::var()).getArray())
            {
                for (const auto& item : *arr)
                {
                    if (!item.isObject()) continue;
                    const juce::String p = item.getProperty("path", "").toString();
                    if (p.isEmpty()) continue;
                    const bool en = static_cast<bool>(item.getProperty("enabled", true));
                    const bool sub = static_cast<bool>(item.getProperty("includeSubfolders", true));

                    bool merged = false;
                    for (auto& existing : folders)
                    {
                        if (existing.path.equalsIgnoreCase(p))
                        {
                            existing.laneEnabled[static_cast<size_t>(s)] = en;
                            merged = true;
                            break;
                        }
                    }
                    if (!merged)
                    {
                        SampleFolderEntry e;
                        e.path = p;
                        e.includeSubfolders = sub;
                        e.laneEnabled = { true, true, true };
                        e.laneEnabled[static_cast<size_t>(s)] = en;
                        folders.push_back(std::move(e));
                    }
                }
            }
        }
        saveConfigToDiskLocked();
    }
}

void SampleFolderManager::saveConfigToDiskLocked() const
{
    const juce::File cfg = getConfigFile();
    cfg.getParentDirectory().createDirectory();

    auto root = new juce::DynamicObject();
    root->setProperty("version", 2);

    juce::Array<juce::var> arr;
    for (const auto& f : folders)
    {
        auto obj = new juce::DynamicObject();
        obj->setProperty("path", f.path);
        obj->setProperty("includeSubfolders", f.includeSubfolders);
        obj->setProperty("enTrans", f.laneEnabled[0]);
        obj->setProperty("enTonal", f.laneEnabled[1]);
        obj->setProperty("enLayer", f.laneEnabled[2]);
        arr.add(juce::var(obj));
    }
    root->setProperty("folders", arr);

    auto rObj = new juce::DynamicObject();
    rObj->setProperty("transient", static_cast<int>(laneRandomTagMask[0]));
    rObj->setProperty("tonal",     static_cast<int>(laneRandomTagMask[1]));
    rObj->setProperty("layer",     static_cast<int>(laneRandomTagMask[2]));
    root->setProperty("randomTagMasks", juce::var(rObj));

    cfg.replaceWithText(juce::JSON::toString(juce::var(root), false));
}

void SampleFolderManager::loadTagCacheFromDisk()
{
    const juce::File cacheFile = getTagCacheFile();
    if (!cacheFile.existsAsFile()) return;

    const juce::var parsed = juce::JSON::parse(cacheFile);
    if (!parsed.isObject()) return;

    const juce::ScopedLock sl(dataLock);
    tagCache.clear();

    if (auto* arr = parsed.getProperty("items", juce::var()).getArray())
    {
        for (const auto& item : *arr)
        {
            if (!item.isObject()) continue;
            const juce::String p = item.getProperty("p", "").toString();
            if (p.isEmpty()) continue;
            if (AudioFileLoader::isIgnoredSystemAudioFile(juce::File(p))) continue;

            CachedTagRecord rec;
            rec.fileSize    = static_cast<juce::int64>(item.getProperty("s", 0));
            rec.modTimeMs   = static_cast<juce::int64>(item.getProperty("m", 0));
            rec.tagMask     = static_cast<uint32_t>(static_cast<int>(item.getProperty("t", 0)));
            rec.durationSec = static_cast<float>(static_cast<double>(item.getProperty("d", 0.0)));
            rec.brightness  = static_cast<float>(static_cast<double>(item.getProperty("b", 0.5)));
            rec.lowRatio    = static_cast<float>(static_cast<double>(item.getProperty("l", 0.0)));
            rec.harmonicity = static_cast<float>(static_cast<double>(item.getProperty("h", 0.0)));
            rec.userLocked  = static_cast<bool>(item.getProperty("u", false));

            tagCache[makePathKey(p)] = rec;
        }
    }
}

void SampleFolderManager::saveTagCacheToDisk()
{
    std::vector<std::pair<std::string, CachedTagRecord>> snap;
    {
        const juce::ScopedLock sl(dataLock);
        snap.reserve(tagCache.size());
        for (const auto& kv : tagCache)
            snap.emplace_back(kv.first, kv.second);
    }

    const juce::File cacheFile = getTagCacheFile();
    cacheFile.getParentDirectory().createDirectory();

    auto root = new juce::DynamicObject();
    root->setProperty("version", 1);

    juce::Array<juce::var> arr;
    arr.ensureStorageAllocated(static_cast<int>(snap.size()));
    for (const auto& kv : snap)
    {
        auto obj = new juce::DynamicObject();
        obj->setProperty("p", juce::String(kv.first));
        obj->setProperty("s", kv.second.fileSize);
        obj->setProperty("m", kv.second.modTimeMs);
        obj->setProperty("t", static_cast<int>(kv.second.tagMask));
        obj->setProperty("d", static_cast<double>(kv.second.durationSec));
        obj->setProperty("b", static_cast<double>(kv.second.brightness));
        obj->setProperty("l", static_cast<double>(kv.second.lowRatio));
        obj->setProperty("h", static_cast<double>(kv.second.harmonicity));
        obj->setProperty("u", kv.second.userLocked);
        arr.add(juce::var(obj));
    }
    root->setProperty("items", arr);

    cacheFile.replaceWithText(juce::JSON::toString(juce::var(root), true)); // コンパクト1行JSONで高速I/O
}
