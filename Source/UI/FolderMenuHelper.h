// ==========================================
// File: FolderMenuHelper.h
// Transient / Tonal / Layer 共通:
// 複数参照フォルダ管理ポップアップ & 右クリックUndo対応 Random ボタン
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
 * 左クリック: ランダムサンプル抽選
 * 右クリック (または Shift+左クリック): 直前のランダムサンプルへ戻す (Undo)
 */
class RandomSampleButton final : public juce::TextButton
{
public:
    explicit RandomSampleButton(const juce::String& text = "RND")
        : juce::TextButton(text)
    {
        setTooltip("Random sample from registered folders (Right-click: Previous)");
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown())
        {
            if (getLocalBounds().contains(e.getPosition()) && onRightClick)
                onRightClick();
            return;
        }
        if (e.mods.isShiftDown())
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
    inline juce::String formatDirButtonText(const SampleFolderManager& mgr, int laneIndex)
    {
        const int total = mgr.getFolderCount(laneIndex);
        if (total <= 0) return "DIR";
        return "DIR:" + juce::String(mgr.getActiveFolderCount(laneIndex));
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
            "Add Sample Folder for " + laneTitle,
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
        auto folders = mgr.getFolders(laneIndex);
        const int totalFiles = mgr.getTotalCachedFileCount(laneIndex);
        const bool scanning = mgr.isScanning(laneIndex);

        juce::PopupMenu menu;

        // ヘッダー情報
        juce::String header = laneTitle + " FOLDERS  ("
            + juce::String(mgr.getActiveFolderCount(laneIndex)) + "/" + juce::String(static_cast<int>(folders.size()))
            + " active, " + (scanning ? "Scanning..." : (juce::String(totalFiles) + " files")) + ")";
        menu.addSectionHeader(header);

        constexpr int kIdAddFolder        = 1;
        constexpr int kIdAddCurrentFolder = 2;
        constexpr int kIdRescan           = 3;
        constexpr int kIdClearAll         = 4;
        constexpr int kIdFolderBase       = 1000; // + idx*10 + action (0=toggle, 1=subfolders, 2=reveal, 3=remove)

        menu.addItem(kIdAddFolder, "+ Add Folder...");

        const bool hasCurrentParent = currentSampleFile.existsAsFile()
                                   && currentSampleFile.getParentDirectory().isDirectory();
        if (hasCurrentParent)
        {
            menu.addItem(kIdAddCurrentFolder,
                         "+ Add Current Folder (" + currentSampleFile.getParentDirectory().getFileName() + ")");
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
                const auto& f = folders[(size_t)i];
                const juce::File dirFile(f.path);
                const bool exists = dirFile.isDirectory();
                juce::String label = dirFile.getFileName();
                if (label.isEmpty()) label = f.path;
                label += "  (" + juce::String(f.cachedFileCount) + ")";
                if (!exists) label += " [Missing]";

                juce::PopupMenu sub;
                sub.addItem(kIdFolderBase + i * 10 + 0, "Include in Random", true, f.enabled);
                sub.addItem(kIdFolderBase + i * 10 + 1, "Include Subfolders", true, f.includeSubfolders);
                sub.addSeparator();
                sub.addItem(-1, f.path, false, false);
                sub.addItem(kIdFolderBase + i * 10 + 2, "Reveal in Explorer", exists, false);
                sub.addSeparator();
                sub.addItem(kIdFolderBase + i * 10 + 3, "Remove Folder");

                // 親項目クリックで即座に ON/OFF 切替、ホバーで詳細サブメニュー
                menu.addSubMenu(label, sub, true, nullptr, f.enabled, kIdFolderBase + i * 10 + 0);
            }
        }

        if (!folders.empty())
        {
            menu.addSeparator();
            menu.addItem(kIdRescan, "Rescan All Folders");
            menu.addItem(kIdClearAll, "Clear All Folders");
        }

        juce::Component::SafePointer<juce::Component> safeOwner(owner);
        auto opts = juce::PopupMenu::Options()
                        .withTargetComponent(targetButton)
                        .withMinimumWidth(240);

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
                if (result == kIdRescan)
                {
                    mgr.triggerRescan(laneIndex);
                    if (onFoldersUpdated) onFoldersUpdated();
                    return;
                }
                if (result == kIdClearAll)
                {
                    mgr.clearFolders(laneIndex);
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
                            mgr.toggleFolderEnabled(laneIndex, idx);
                        else if (action == 1)
                            mgr.toggleIncludeSubfolders(laneIndex, idx);
                        else if (action == 2)
                            juce::File(folders[(size_t)idx].path).revealToUser();
                        else if (action == 3)
                            mgr.removeFolder(laneIndex, idx);

                        if (onFoldersUpdated) onFoldersUpdated();
                    }
                }
            });
    }
}
