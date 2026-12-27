// ==========================================
// File: PresetManager.h
// ANATOMY プラグイン内プリセット管理 (%APPDATA%/OTODESK/ANATOMY/Presets/*.anat)
// - 軽量モード (設定＋ファイルパス参照) / ポータブルモード (サンプル音声同梱) 切替対応
// - プリセット一覧・前/次切替・削除・リネーム・リビール
// ==========================================
#pragma once

#include <juce_core/juce_core.h>
#include <vector>
#include <algorithm>

class PresetManager
{
public:
    static constexpr const char* kExtension = ".anat";

    static juce::File getPresetsDirectory()
    {
        auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("OTODESK")
                       .getChildFile("ANATOMY")
                       .getChildFile("Presets");
        if (!dir.exists())
            dir.createDirectory();
        return dir;
    }

    static std::vector<juce::File> listPresetFiles()
    {
        auto dir = getPresetsDirectory();
        auto raw = dir.findChildFiles(juce::File::findFiles, false, juce::String("*") + kExtension);
        std::vector<juce::File> out;
        out.reserve(static_cast<size_t>(raw.size()));
        for (const auto& f : raw)
            if (f.existsAsFile())
                out.push_back(f);
        std::sort(out.begin(), out.end(), [](const juce::File& a, const juce::File& b) {
            return a.getFileNameWithoutExtension().compareNatural(b.getFileNameWithoutExtension()) < 0;
        });
        return out;
    }

    static juce::File makePresetFile(const juce::String& name)
    {
        juce::String safe = juce::File::createLegalFileName(name.trim());
        if (safe.isEmpty()) safe = "Untitled";
        if (safe.endsWithIgnoreCase(kExtension))
            safe = safe.dropLastCharacters(static_cast<int>(std::strlen(kExtension)));
        return getPresetsDirectory().getChildFile(safe + kExtension);
    }

    static juce::File getNeighborPreset(const juce::File& currentFile, bool isNext)
    {
        auto list = listPresetFiles();
        if (list.empty()) return {};
        if (list.size() == 1) return list[0];

        int idx = -1;
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
        {
            if (list[static_cast<size_t>(i)] == currentFile)
            {
                idx = i;
                break;
            }
        }
        if (idx < 0) return isNext ? list.front() : list.back();
        const int nextIdx = isNext ? ((idx + 1) % static_cast<int>(list.size()))
                                   : ((idx - 1 + static_cast<int>(list.size())) % static_cast<int>(list.size()));
        return list[static_cast<size_t>(nextIdx)];
    }

    static bool isPresetEmbedded(const juce::File& file) noexcept
    {
        juce::FileInputStream in(file);
        if (!in.openedOk()) return false;
        if (in.readInt() != 0x414E5031) return false; // "ANP1"
        const int ver = in.readInt();
        if (ver < 1) return false;
        return in.readBool();
    }
};
