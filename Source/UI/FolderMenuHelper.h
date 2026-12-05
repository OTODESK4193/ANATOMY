// ==========================================
// File: FolderMenuHelper.h
// Transient / Tonal / Layer 共通:
// ベクター矢印ボタン / 右クリックUndo対応Random / 全レーン共通ライブラリ管理メニュー
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../DSP/SampleFolderManager.h"
#include "ColorPalette.h"
#include <functional>
#include <memory>

/**
 * ArrowNavButton
 * 幅が狭いレーンヘッダーでもテキスト省略 ("..") が絶対に起きないベクター矢印ボタン (◀ / ▶)
 */
class ArrowNavButton final : public juce::Button
{
public:
    ArrowNavButton(bool pointsRight, std::function<juce::Colour()> colourGetter)
        : juce::Button(pointsRight ? "Next" : "Prev"),
          isRight(pointsRight),
          getAccent(std::move(colourGetter))
    {
        setTooltip(pointsRight ? "Next sample in folder" : "Previous sample in folder");
    }

    void paintButton(juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto r = getLocalBounds().toFloat().reduced(0.5f);
        auto bg = AnatomyColors::knobTrack;
        if (down) bg = bg.brighter(0.25f);
        else if (highlighted) bg = bg.brighter(0.14f);

        g.setColour(bg);
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(r, 4.0f, 1.0f);

        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        const float halfW = 3.6f;
        const float halfH = 4.2f;

        juce::Path tri;
        if (isRight)
        {
            tri.addTriangle(cx - halfW + 0.5f, cy - halfH,
                            cx - halfW + 0.5f, cy + halfH,
                            cx + halfW + 0.5f, cy);
        }
        else
        {
            tri.addTriangle(cx + halfW - 0.5f, cy - halfH,
                            cx + halfW - 0.5f, cy + halfH,
                            cx - halfW - 0.5f, cy);
        }

        const juce::Colour col = getAccent ? getAccent() : AnatomyColors::text;
        g.setColour(highlighted ? col.brighter(0.2f) : col);
        g.fillPath(tri);
    }

private:
    bool isRight = false;
    std::function<juce::Colour()> getAccent;
};

/**
 * RandomSampleButton
 * 左クリック: 登録フォルダ＋タグ連動ランダムサンプル抽選
 * 右クリック (または Shift+左クリック): 直前のランダムサンプルへ戻す (Undo)
 */
class RandomSampleButton final : public juce::TextButton
{
public:
    explicit RandomSampleButton(const juce::String& text = "RND")
        : juce::TextButton(text)
    {
        setTooltip("Random sample from shared library (Right-click: Previous)");
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown() || e.mods.isShiftDown())
        {
            if (getLocalBounds().contains(e.getPosition()) && onRightClick)
                onRightClick();
            return;
        }
        juce::TextButton::mouseUp(e);
    }

    std::function<void()> onRightClick;
};

namespace FolderMenuHelper
{
    inline juce::Colour getTagColour(uint32_t bit) noexcept
    {
        switch (bit)
        {
            case SampleTag::Transient: return AnatomyColors::mint;
            case SampleTag::Tonal:     return AnatomyColors::pink;
            case SampleTag::Bass:      return AnatomyColors::lavender;
            case SampleTag::Perc:      return AnatomyColors::peach;
            case SampleTag::Loop:      return AnatomyColors::babyBlue;
            case SampleTag::FX:        return AnatomyColors::lilac;
            case SampleTag::Texture:   return AnatomyColors::sage;
            default:                   return AnatomyColors::text;
        }
    }

    inline juce::String formatTagMaskSummary(uint32_t mask)
    {
        if (mask == SampleTag::None) return "ALL";
        juce::StringArray parts;
        for (uint32_t bit : SampleTag::kAllBits)
            if ((mask & bit) != 0u)
                parts.add(SampleTag::getShortBadge(bit));
        return parts.isEmpty() ? "ALL" : parts.joinIntoString("+");
    }

    inline juce::String formatDirButtonText(const SampleFolderManager& mgr, int laneIndex)
    {
        const int total = mgr.getFolderCount();
        if (total <= 0) return "DIR";
        return "DIR:" + juce::String(mgr.getActiveFolderCount(laneIndex));
    }

    inline juce::String formatRndTooltip(const SampleFolderManager& mgr, int laneIndex)
    {
        const juce::String tagStr = formatTagMaskSummary(mgr.getRandomTagMask(laneIndex));
        return "Random [" + tagStr + "] from active folders (Right-click: Previous)";
    }

    inline void launchAddFolderChooser(
        juce::Component* owner,
        std::unique_ptr<juce::FileChooser>& chooserSlot,
        SampleFolderManager& mgr,
        int laneIndex,
        const juce::String& laneTitle,
        const juce::File& initialDir,
        std::function<void()> onFoldersUpdated)
    {
        juce::File startDir = initialDir.isDirectory()
            ? initialDir
            : juce::File::getSpecialLocation(juce::File::userMusicDirectory);

        chooserSlot = std::make_unique<juce::FileChooser>(
            "Add Folder to Shared Sample Library (" + laneTitle + ")",
            startDir);

        juce::Component::SafePointer<juce::Component> safeOwner(owner);
        chooserSlot->launchAsync(
            juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safeOwner, &mgr, laneIndex, onFoldersUpdated = std::move(onFoldersUpdated)](const juce::FileChooser& fc)
            {
                if (safeOwner == nullptr) return;
                auto dir = fc.getResult();
                if (dir.isDirectory())
                {
                    mgr.addFolder(laneIndex, dir, true);
                    if (onFoldersUpdated) onFoldersUpdated();
                }
            });
    }

    inline void showFolderPopupMenu(
        juce::Component* owner,
        juce::Component* targetButton,
        std::unique_ptr<juce::FileChooser>& chooserSlot,
        SampleFolderManager& mgr,
        int laneIndex,
        const juce::String& laneTitle,
        const juce::File& currentSampleFile,
        std::function<void()> onFoldersUpdated)
    {
        auto folders = mgr.getFolders();
        const int totalFiles = mgr.getTotalCachedFileCount(laneIndex);
        const int analyzed = mgr.getAnalyzedFileCount();
        const int totalLib = mgr.getTotalLibraryFileCount();
        const bool scanning = mgr.isScanning();
        const uint32_t rndMask = mgr.getRandomTagMask(laneIndex);

        juce::PopupMenu menu;

        juce::String header = "SHARED LIBRARY  ("
            + juce::String(mgr.getActiveFolderCount(laneIndex)) + "/" + juce::String(static_cast<int>(folders.size()))
            + " active for " + laneTitle + ", "
            + (scanning ? ("Tagging " + juce::String(analyzed) + "/" + juce::String(totalLib))
                        : (juce::String(totalFiles) + " files"))
            + ")";
        menu.addSectionHeader(header);

        constexpr int kIdAddFolder        = 1;
        constexpr int kIdAddCurrentFolder = 2;
        constexpr int kIdRescanNew        = 3;
        constexpr int kIdReanalyzeAll     = 4;
        constexpr int kIdClearAll         = 5;
        constexpr int kIdRndTagAll        = 200;
        constexpr int kIdRndTagBase       = 201; // + tagIdx (0..6)
        constexpr int kIdFolderBase       = 1000; // + idx*10 + action (0=toggle lane, 1=subfolders, 2=reveal, 3=remove)

        menu.addItem(kIdAddFolder, "+ Add Folder to Shared Library...");

        const bool hasCurrentParent = currentSampleFile.existsAsFile()
                                   && currentSampleFile.getParentDirectory().isDirectory();
        if (hasCurrentParent)
        {
            menu.addItem(kIdAddCurrentFolder,
                         "+ Add Current Folder (" + currentSampleFile.getParentDirectory().getFileName() + ")");
        }

        // --- RND タグ連動フィルタ サブメニュー ---
        {
            juce::PopupMenu rndSub;
            rndSub.addItem(kIdRndTagAll, "All Tags (No Filter)", true, rndMask == SampleTag::None);
            rndSub.addSeparator();
            for (int t = 0; t < SampleTag::kNumTags; ++t)
            {
                const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(t)];
                rndSub.addItem(kIdRndTagBase + t, SampleTag::getName(bit), true, (rndMask & bit) != 0u);
            }
            menu.addSubMenu("Random Tag Filter [" + formatTagMaskSummary(rndMask) + "]", rndSub);
        }

        menu.addSeparator();

        if (folders.empty())
        {
            menu.addItem(-1, "(No folders registered yet)", false, false);
        }
        else
        {
            for (int i = 0; i < static_cast<int>(folders.size()); ++i)
            {
                const auto& f = folders[static_cast<size_t>(i)];
                const juce::File dirFile(f.path);
                const bool exists = dirFile.isDirectory();
                const bool enabledHere = f.isEnabledForLane(laneIndex);

                juce::String label = dirFile.getFileName();
                if (label.isEmpty()) label = f.path;
                label += "  (" + juce::String(f.cachedFileCount) + ")";
                if (!exists) label += " [Missing]";

                juce::PopupMenu sub;
                sub.addItem(kIdFolderBase + i * 10 + 0, "Active for " + laneTitle, true, enabledHere);
                sub.addItem(kIdFolderBase + i * 10 + 1, "Include Subfolders", true, f.includeSubfolders);
                sub.addSeparator();
                sub.addItem(-1, f.path, false, false);
                sub.addItem(kIdFolderBase + i * 10 + 2, "Reveal in Explorer", exists, false);
                sub.addSeparator();
                sub.addItem(kIdFolderBase + i * 10 + 3, "Remove from Shared Library");

                menu.addSubMenu(label, sub, true, nullptr, enabledHere, kIdFolderBase + i * 10 + 0);
            }
        }

        if (!folders.empty())
        {
            menu.addSeparator();
            menu.addItem(kIdRescanNew,    "Rescan Folders (New Files)");
            menu.addItem(kIdReanalyzeAll, "Re-analyze All Auto Tags");
            menu.addItem(kIdClearAll,     "Clear All Shared Folders");
        }

        juce::Component::SafePointer<juce::Component> safeOwner(owner);
        auto opts = juce::PopupMenu::Options()
                        .withTargetComponent(targetButton)
                        .withMinimumWidth(260);

        menu.showMenuAsync(opts,
            [safeOwner, &chooserSlot, &mgr, laneIndex, laneTitle, currentSampleFile,
             folders = std::move(folders), onFoldersUpdated = std::move(onFoldersUpdated)](int result) mutable
            {
                if (safeOwner == nullptr || result == 0) return;

                if (result == kIdAddFolder)
                {
                    juce::File initDir = currentSampleFile.existsAsFile()
                        ? currentSampleFile.getParentDirectory()
                        : juce::File();
                    launchAddFolderChooser(safeOwner.getComponent(), chooserSlot, mgr, laneIndex,
                                           laneTitle, initDir, std::move(onFoldersUpdated));
                    return;
                }
                if (result == kIdAddCurrentFolder && currentSampleFile.existsAsFile())
                {
                    mgr.addFolder(laneIndex, currentSampleFile.getParentDirectory(), true);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result == kIdRescanNew)
                {
                    mgr.triggerRescanAll(false);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result == kIdReanalyzeAll)
                {
                    mgr.triggerRescanAll(true);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result == kIdClearAll)
                {
                    mgr.clearAllFolders();
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result == kIdRndTagAll)
                {
                    mgr.setRandomTagMask(laneIndex, SampleTag::None);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result >= kIdRndTagBase && result < kIdRndTagBase + SampleTag::kNumTags)
                {
                    const uint32_t bit = SampleTag::kAllBits[static_cast<size_t>(result - kIdRndTagBase)];
                    mgr.toggleRandomTagBit(laneIndex, bit);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result >= kIdFolderBase)
                {
                    const int rel = result - kIdFolderBase;
                    const int idx = rel / 10;
                    const int action = rel % 10;
                    if (idx >= 0 && idx < static_cast<int>(folders.size()))
                    {
                        if (action == 0)
                            mgr.toggleFolderEnabledForLane(laneIndex, idx);
                        else if (action == 1)
                            mgr.toggleIncludeSubfolders(idx);
                        else if (action == 2)
                            juce::File(folders[static_cast<size_t>(idx)].path).revealToUser();
                        else if (action == 3)
                            mgr.removeFolder(idx);

                        if (onFoldersUpdated) onFoldersUpdated();
                    }
                }
            });
    }
}
