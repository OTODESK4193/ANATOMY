// ==========================================
// File: PluginEditor.cpp
// ANATOMY V1.1.0 (Granular Style Modern Edition)
// ==========================================
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BuildVersion.h"
#include "DSP/AudioFileLoader.h"
#include <cmath>
#include <algorithm>

namespace
{
    constexpr int kHeaderH  = 58;
    constexpr int kSepBarH  = 70;
    constexpr int kFullMixH = 136;
    constexpr int kLanesH   = 236;
    constexpr int kFxH      = 268;
    constexpr int kMargin   = 16;
}

AnatomyAudioProcessorEditor::AnatomyAudioProcessorEditor(AnatomyAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      separationBar(p),
      fullMixLane(p),
      transientLane(p),
      tonalLane(p),
      layerLane(p),
      fxRackView(p),
      sampleBrowser(p)
{
    formatManager.registerBasicFormats();
    setLookAndFeel(&arcLookAndFeel);

    // --- 1段目: ヘッダーボタン ---
    auto styleHeaderButton = [](juce::TextButton& b, juce::Colour c) {
        b.setColour(juce::TextButton::buttonColourId, AnatomyColors::knobTrack);
        b.setColour(juce::TextButton::textColourOffId, c);
    };

    styleHeaderButton(initButton,  AnatomyColors::rose);
    styleHeaderButton(loadButton,  AnatomyColors::text);
    styleHeaderButton(prevLoadBtn, AnatomyColors::text);
    styleHeaderButton(nextLoadBtn, AnatomyColors::text);
    styleHeaderButton(resetButton, AnatomyColors::textDim);

    initButton.setTooltip("Clear all lanes and initialize plugin state");
    initButton.onClick = [this]
    {
        confirmThen("Initialize All Lanes",
                    juce::String::fromUTF8("すべてのレーンの音源を空にして初期状態に戻しますか？"),
                    [this] { initializeAllLanes(); });
    };

    loadButton.setTooltip("Open Smart Sample Browser for FullMix source");
    loadButton.onClick = [this]
    {
        sampleBrowser.openForLane(0);
    };

    prevLoadBtn.onClick = [this] { navigateFullMixSample(false); };
    nextLoadBtn.onClick = [this] { navigateFullMixSample(true); };

    resetButton.onClick = [this]
    {
        confirmThen("Reset Parameters",
                    juce::String::fromUTF8("すべてのパラメータをデフォルトに戻しますか？"),
                    [this] { resetAllParameters(); });
    };

    addAndMakeVisible(initButton);
    addAndMakeVisible(loadButton);
    addAndMakeVisible(prevLoadBtn);
    addAndMakeVisible(nextLoadBtn);
    addAndMakeVisible(resetButton);

    // テーマ選択
    themeCombo.addItemList(AnatomyColors::getThemeNames(), 1);
    themeCombo.setSelectedId(1, juce::dontSendNotification);
    themeCombo.onChange = [this]
    {
        int idx = themeCombo.getSelectedId() - 1;
        AnatomyColors::setTheme(idx);
        lastThemeIndex = idx;
        separationBar.updateThemeColors();
        repaint();
        for (auto* child : getChildren()) child->repaint();
    };
    addAndMakeVisible(themeCombo);

    // --- 1.5段目: Separation Engine Bar ---
    addAndMakeVisible(separationBar);

    // --- 2段目: FullMix & Layer (50% スプリット) ---
    fullMixLane.setSelected(true); // 初期選択
    fullMixLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::FullMix) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::FullMix);
            safeThis->fullMixLane.setSelected(true);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    fullMixLane.onBeforeChanged = [this] {
        repaint();
    };
    fullMixLane.onFileDropped = [this](const juce::File& file) {
        loadAudioFile(file);
    };
    addAndMakeVisible(fullMixLane);

    // LayerLaneView (右半分表示)
    layerLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Layer) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Layer);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(true);
            safeThis->repaint();
        });
    };
    layerLane.onSampleChanged = [this] {
        audioProcessor.offlineMixRenderer.triggerRender();
        repaint();
    };
    layerLane.onSoloChanged = [this] {
        updateSoloButtonStates();
    };
    layerLane.onBrowseRequested = [this] {
        sampleBrowser.openForLane(3);
    };
    layerLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(layerLane);

    // --- 3段目: TransientView & TonalView ---
    transientLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Transient) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Transient);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(true);
            safeThis->tonalLane.setSelected(false);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    transientLane.onSampleChanged = [this] {
        audioProcessor.offlineMixRenderer.triggerRender();
        repaint();
    };
    transientLane.onSoloChanged = [this] {
        updateSoloButtonStates();
    };
    transientLane.onBrowseRequested = [this] {
        sampleBrowser.openForLane(1);
    };
    transientLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(transientLane);

    tonalLane.onSelectLane = [this] {
        if (fxRackView.getTargetRoute() == TargetRoute::Tonal) return;
        juce::Component::SafePointer<AnatomyAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis] {
            if (safeThis == nullptr) return;
            safeThis->fxRackView.setTargetRoute(TargetRoute::Tonal);
            safeThis->fullMixLane.setSelected(false);
            safeThis->transientLane.setSelected(false);
            safeThis->tonalLane.setSelected(true);
            safeThis->layerLane.setSelected(false);
            safeThis->repaint();
        });
    };
    tonalLane.onSampleChanged = [this] {
        audioProcessor.offlineMixRenderer.triggerRender();
        repaint();
    };
    tonalLane.onSoloChanged = [this] {
        updateSoloButtonStates();
    };
    tonalLane.onBrowseRequested = [this] {
        sampleBrowser.openForLane(2);
    };
    tonalLane.onFoldersChanged = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addAndMakeVisible(tonalLane);

    // --- 4段目: Card FX Rack ---
    fxRackView.onRouteTabChanged = [this](TargetRoute route) {
        fullMixLane.setSelected(route == TargetRoute::FullMix);
        transientLane.setSelected(route == TargetRoute::Transient);
        tonalLane.setSelected(route == TargetRoute::Tonal);
        layerLane.setSelected(route == TargetRoute::Layer);
        repaint();
    };
    addAndMakeVisible(fxRackView);

    // --- 独自スマートサンプルブラウザ (オーバーレイ) ---
    sampleBrowser.onSampleChosen = [this](int laneIndex, const juce::File& file) {
        if (laneIndex == 0)      loadAudioFile(file);
        else if (laneIndex == 1) transientLane.loadSampleFile(file);
        else if (laneIndex == 2) tonalLane.loadSampleFile(file);
        else if (laneIndex == 3) layerLane.loadSampleFile(file);
    };
    sampleBrowser.onLibraryUpdated = [this] {
        transientLane.refreshFolderIndicators();
        tonalLane.refreshFolderIndicators();
        layerLane.refreshFolderIndicators();
    };
    addChildComponent(sampleBrowser);

    updateSoloButtonStates();

    // 画面を開き直した際にも既存のレンダリング結果を即時反映して波形を表示
    lastSeenSeparationGen = audioProcessor.getSeparationGeneration();
    juce::AudioBuffer<float> initFull, initTrans, initTonal, initLayer;
    std::vector<float> initRatios;
    if (audioProcessor.offlineMixRenderer.getRenderedResults(initFull, initTrans, initTonal, initLayer, initRatios, true))
    {
        if (fullMixLane.isBeforeActive())
            fullMixLane.setWaveBuffer(audioProcessor.getRawInputBufferForUI());
        else
        {
            fullMixLane.setWaveBuffer(initFull);
            fullMixLane.setWaveRatioData(initRatios);
        }
        transientLane.setWaveBuffer(initTrans, true);
        tonalLane.setWaveBuffer(initTonal);
        layerLane.setWaveBuffer(initLayer);
    }

    // 最新レンダリングをバックグラウンドにリクエスト
    audioProcessor.offlineMixRenderer.triggerRender();

    tooltipWindow = std::make_unique<juce::TooltipWindow>(this, 450);

    setSize(1080, 800);
    startTimer(30); // 30Hzで波形とHUDをリフレッシュ
}

AnatomyAudioProcessorEditor::~AnatomyAudioProcessorEditor()
{
    stopTimer();
    tooltipWindow.reset();
    removeAllChildren();
    setLookAndFeel(nullptr);
}

void AnatomyAudioProcessorEditor::updateSoloButtonStates()
{
    transientLane.updateSoloState();
    tonalLane.updateSoloState();
    layerLane.updateSoloState();
}

void AnatomyAudioProcessorEditor::resetAllParameters()
{
    // 1. カスタムサンプルをクリアして最初のHPSS分離音源に戻す
    audioProcessor.clearCustomSampleFromUI(1);
    audioProcessor.clearCustomSampleFromUI(2);
    audioProcessor.clearCustomSampleFromUI(3);

    // 2. APVTS パラメータをデフォルト値に戻す
    for (auto* param : audioProcessor.getParameters())
        param->setValueNotifyingHost(param->getDefaultValue());

    // 3. FX ラックのスロット配置・ChipBar をデフォルト順にリセット
    fxRackView.resetAllSlotsToDefault();

    // 4. Solo モードを解除
    audioProcessor.setSoloMode(0);
    updateSoloButtonStates();

    // 5. UIのBROWSEボタン表示をリセット
    transientLane.resetCustomSampleState();
    tonalLane.resetCustomSampleState();
    layerLane.resetCustomSampleState();
    transientLane.requestAutoFit();

    // 6. Start / End オフセットとフェードを初期化
    double sr = audioProcessor.getFileSampleRate();
    float durMs = (sr > 0.0) ? (static_cast<float>(audioProcessor.getRawInputBufferForUI().getNumSamples()) / static_cast<float>(sr)) * 1000.0f : 0.0f;
    audioProcessor.setOffsetsFromUI(0, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(1, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(2, 0.0f, durMs);
    audioProcessor.setOffsetsFromUI(3, 0.0f, durMs);
    audioProcessor.setFadeFromUI(1, 0.0f, 0.0f, 0.0f, 0.0f);
    audioProcessor.setFadeFromUI(2, 0.0f, 0.0f, 0.0f, 0.0f);
    audioProcessor.setFadeFromUI(3, 0.0f, 0.0f, 0.0f, 0.0f);

    audioProcessor.offlineMixRenderer.triggerRender();
    repaint();
}

void AnatomyAudioProcessorEditor::initializeAllLanes()
{
    // 1. APVTS 全パラメータと FX ラック・Solo・Before 状態を先にデフォルトへ戻す
    for (auto* param : audioProcessor.getParameters())
        param->setValueNotifyingHost(param->getDefaultValue());

    fxRackView.resetAllSlotsToDefault();
    audioProcessor.setSoloMode(0);
    updateSoloButtonStates();
    fullMixLane.resetBeforeState();

    // 2. パラメータ変更で立った再解析/再レンダフラグごと全レーンのオーディオバッファを完全クリア
    audioProcessor.clearAllSamples();
    lastSeenSeparationGen = audioProcessor.getSeparationGeneration();
    wasProcessing = false;

    // 3. 各レーンの BROWSE 表示と波形を空状態へリセット
    transientLane.resetCustomSampleState();
    tonalLane.resetCustomSampleState();
    layerLane.resetCustomSampleState();

    juce::AudioBuffer<float> emptyBuf;
    std::vector<float> emptyRatios;
    fullMixLane.setWaveRatioData(emptyRatios);
    fullMixLane.setWaveBuffer(emptyBuf);
    transientLane.setWaveBuffer(emptyBuf, true);
    tonalLane.setWaveBuffer(emptyBuf);
    layerLane.setWaveBuffer(emptyBuf);

    fullMixLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    transientLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    tonalLane.setWaveOffsets(0.0f, 0.0f, 44100.0);
    layerLane.setWaveOffsets(0.0f, 0.0f, 44100.0);

    transientLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);
    tonalLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);
    layerLane.setWaveFade(0.0f, 0.0f, 0.0f, 0.0f);

    separationBar.syncFromProcessor(true);
    repaint();
}

void AnatomyAudioProcessorEditor::confirmThen(const juce::String& title, const juce::String& message, std::function<void()> action)
{
    juce::AlertWindow::showOkCancelBox(
        juce::MessageBoxIconType::QuestionIcon, title, message, "Yes", "No", this,
        juce::ModalCallbackFunction::create([action](int result)
        {
            if (result == 1 && action != nullptr) action();
        }));
}

bool AnatomyAudioProcessorEditor::isInterestedInFileDrag(const juce::StringArray&)
{
    return true;
}

void AnatomyAudioProcessorEditor::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (audioProcessor.isCurrentlyProcessing() || files.size() == 0) return;

    juce::File file(files[0]);
    auto ext = file.getFileExtension().toLowerCase();
    if (ext != ".wav" && ext != ".aif" && ext != ".aiff" && ext != ".mp3" && ext != ".flac") return;

    juce::Point<int> dropPoint(x, y);

    if (fullMixLane.getBounds().contains(dropPoint))
    {
        loadAudioFile(file);
    }
}

void AnatomyAudioProcessorEditor::timerCallback()
{
    audioProcessor.handleAsyncReanalysis();
    audioProcessor.flushPendingExports();
    separationBar.syncFromProcessor();
    fxRackView.synchronizeDetailsFromParameters();

    // 波形バッファの取得と更新（新規レンダ完了時のみバッファと波形を再生成）
    juce::AudioBuffer<float> tempTrans, tempTonal, tempFullMix, tempLayer;
    std::vector<float> mixRatios;
    if (audioProcessor.offlineMixRenderer.getRenderedResults(tempFullMix, tempTrans, tempTonal, tempLayer, mixRatios))
    {
        const uint64_t curGen = audioProcessor.getSeparationGeneration();
        const bool sepUpdated = (curGen != lastSeenSeparationGen);
        if (sepUpdated) lastSeenSeparationGen = curGen;

        if (fullMixLane.isBeforeActive())
            fullMixLane.setWaveBuffer(audioProcessor.getRawInputBufferForUI());
        else
        {
            fullMixLane.setWaveBuffer(tempFullMix);
            fullMixLane.setWaveRatioData(mixRatios);
        }

        // 分離更新時 (Time / Hybrid 切替・再分離完了時) は抽出トランジェント範囲へ自動拡大フィット
        transientLane.setWaveBuffer(tempTrans, sepUpdated);
        tonalLane.setWaveBuffer(tempTonal);
        layerLane.setWaveBuffer(tempLayer);
    }

    double sr = audioProcessor.getFileSampleRate();
    if (sr <= 0.0) sr = 44100.0;

    fullMixLane.setWaveOffsets(audioProcessor.fullMixStartOffsetMs, audioProcessor.fullMixEndOffsetMs, sr);
    transientLane.setWaveOffsets(audioProcessor.transStartOffsetMs, audioProcessor.transEndOffsetMs, sr);
    tonalLane.setWaveOffsets(audioProcessor.tonalStartOffsetMs, audioProcessor.tonalEndOffsetMs, sr);
    layerLane.setWaveOffsets(audioProcessor.layerStartOffsetMs, audioProcessor.layerEndOffsetMs, sr);

    // フェード設定の反映
    float tInMs, tOutMs, tInTension, tOutTension;
    audioProcessor.getFadeForUI(1, tInMs, tOutMs, tInTension, tOutTension);
    transientLane.setWaveFade(tInMs, tOutMs, tInTension, tOutTension);

    float oInMs, oOutMs, oInTension, oOutTension;
    audioProcessor.getFadeForUI(2, oInMs, oOutMs, oInTension, oOutTension);
    tonalLane.setWaveFade(oInMs, oOutMs, oInTension, oOutTension);
    
    float lInMs, lOutMs, lInTension, lOutTension;
    audioProcessor.getFadeForUI(3, lInMs, lOutMs, lInTension, lOutTension);
    layerLane.setWaveFade(lInMs, lOutMs, lInTension, lOutTension);

    // HUD更新
    auto& rawBuf = audioProcessor.getRawInputBufferForUI();
    if (rawBuf.getNumSamples() > 0)
    {
        double lengthSec = (double)rawBuf.getNumSamples() / sr;
        hudFile = "Sample: Loaded (" + juce::String(lengthSec, 2) + "s)";
        hudSr   = "Rate: " + juce::String((int)sr) + " Hz";
    }
    else
    {
        hudFile = "Sample: (No file loaded)";
        hudSr   = "Rate: 44100 Hz";
    }

    if (audioProcessor.isCurrentlyProcessing())
    {
        int percent = (int)std::round(audioProcessor.getHpssProgress() * 100.0f);
        hudStatus = "SPLICING SOURCE ATOMS... " + juce::String(percent) + "%";
    }
    else
    {
        hudStatus = "Engine: Ready";
    }

    // ヘッダーHUDと選択エリア名表示を常に最新化
    repaint(310, 8, getWidth() - 310, 36);

    if (wasProcessing && !audioProcessor.isCurrentlyProcessing())
    {
        wasProcessing = false;
        updateSoloButtonStates();
        repaint();
    }

    repaint(0, 0, getWidth(), kHeaderH);
}

void AnatomyAudioProcessorEditor::paint(juce::Graphics& g)
{
    // 全体背景
    g.fillAll(AnatomyColors::bg);

    // --- 1段目: ヘッダー ---
    // グラデーションタイトルロゴ
    g.setFont(juce::Font(juce::FontOptions(22.0f, juce::Font::bold)));
    juce::ColourGradient titleGrad(AnatomyColors::mint, 20.0f, 16.0f,
                                   AnatomyColors::pink, 240.0f, 36.0f, false);
    titleGrad.addColour(0.5, AnatomyColors::lavender);
    g.setGradientFill(titleGrad);
    g.drawText("A N A T O M Y", 20, 8, 220, 26, juce::Justification::centredLeft);

    g.setColour(AnatomyColors::textDim);
    g.setFont(juce::Font(juce::FontOptions(10.5f)));
    g.drawText("OTODESK  |  Anatomy V" ANATOMY_VERSION_STRING "  4D Hybrid & Time Audio Splice", 22, 34, 380, 14, juce::Justification::centredLeft);

    // HUD (ロゴ右側・2行)
    g.setFont(juce::Font(juce::FontOptions(10.5f)));
    g.setColour(AnatomyColors::text.withAlpha(0.85f));
    g.drawText(hudFile + "   " + hudSr, 320, 12, 300, 14, juce::Justification::centredLeft);

    g.setColour(audioProcessor.isCurrentlyProcessing() ? AnatomyColors::accentTransient : AnatomyColors::textDim);
    g.drawText(hudStatus, 320, 30, 90, 14, juce::Justification::centredLeft);

    // 選択エリアのサンプル名表示 (Engine: Ready の右隣)
    {
        TargetRoute route = fxRackView.getTargetRoute();
        juce::String selectedLaneName;
        juce::String selectedSampleName;
        juce::Colour selectedColour = AnatomyColors::textDim;

        if (route == TargetRoute::Transient)
        {
            selectedLaneName = "TRANSIENT";
            selectedColour = AnatomyColors::accentTransient;
            if (audioProcessor.isCustomSampleLoaded(1))
            {
                auto f = audioProcessor.getLastLoadedFile(1);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(1);
            }
            else
            {
                auto f = audioProcessor.getLastLoadedFile(0);
                if (f.existsAsFile()) selectedSampleName = f.getFileName();
            }
        }
        else if (route == TargetRoute::Tonal)
        {
            selectedLaneName = "TONAL";
            selectedColour = AnatomyColors::accentTonal;
            if (audioProcessor.isCustomSampleLoaded(2))
            {
                auto f = audioProcessor.getLastLoadedFile(2);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(2);
            }
            else
            {
                auto f = audioProcessor.getLastLoadedFile(0);
                if (f.existsAsFile()) selectedSampleName = f.getFileName();
            }
        }
        else if (route == TargetRoute::Layer)
        {
            selectedLaneName = "LAYER";
            selectedColour = AnatomyColors::peach;
            if (audioProcessor.isCustomSampleLoaded(3))
            {
                auto f = audioProcessor.getLastLoadedFile(3);
                selectedSampleName = f.existsAsFile() ? f.getFileName() : audioProcessor.getCustomSampleName(3);
            }
            else
            {
                selectedSampleName = "(No Sample)";
            }
        }
        else // FullMix
        {
            selectedLaneName = "FULLMIX";
            selectedColour = AnatomyColors::accentFull;
            auto f = audioProcessor.getLastLoadedFile(0);
            if (f.existsAsFile()) selectedSampleName = f.getFileName();
        }

        if (selectedSampleName.isEmpty())
            selectedSampleName = "(No Sample)";

        int sampleX = 415;
        int rightLimit = (initButton.getX() > sampleX) ? (initButton.getX() - 10) : (getWidth() - 360);
        int maxSampleW = rightLimit - sampleX;
        if (maxSampleW > 50)
        {
            g.setFont(juce::Font(juce::FontOptions(10.5f, juce::Font::bold)));
            g.setColour(selectedColour);
            g.drawText("[" + selectedLaneName + "]  " + selectedSampleName,
                       sampleX, 30, maxSampleW, 14, juce::Justification::centredLeft, true);
        }
    }

    // 解析中オーバーレイ表示
    if (audioProcessor.isCurrentlyProcessing())
    {
        g.setColour(juce::Colours::black.withAlpha(0.6f));
        g.fillRect(0, kHeaderH, getWidth(), getHeight() - kHeaderH);

        float progress = audioProcessor.getHpssProgress();
        int percent = static_cast<int>(std::round(progress * 100.0f));

        g.setColour(AnatomyColors::panel);
        g.fillRoundedRectangle((float)getWidth() / 2 - 160, (float)getHeight() / 2 - 40, 320.0f, 80.0f, 8.0f);
        g.setColour(AnatomyColors::accentTransient);
        g.drawRoundedRectangle((float)getWidth() / 2 - 160, (float)getHeight() / 2 - 40, 320.0f, 80.0f, 8.0f, 1.5f);

        g.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
        g.drawText("SPLICING SOURCE ATOMS: " + juce::String(percent) + "%",
                   getWidth() / 2 - 150, getHeight() / 2 - 30, 300, 24, juce::Justification::centred);

        // プログレスバー
        g.setColour(AnatomyColors::knobTrack);
        g.fillRoundedRectangle((float)getWidth() / 2 - 120, (float)getHeight() / 2 + 6, 240.0f, 10.0f, 5.0f);
        g.setColour(AnatomyColors::mint);
        g.fillRoundedRectangle((float)getWidth() / 2 - 120, (float)getHeight() / 2 + 6, 240.0f * progress, 10.0f, 5.0f);
    }
}

void AnatomyAudioProcessorEditor::resized()
{
    // --- 1段目: ヘッダーボタン (右側) ---
    // [INIT] -> [LOAD] -> [◀] -> [▶] -> [RESET] -> [THEME]
    int hX = getWidth() - kMargin;

    hX -= 90;
    themeCombo.setBounds(hX, 16, 90, 24);

    hX -= 10;
    hX -= 64;
    resetButton.setBounds(hX, 16, 64, 24);

    hX -= 8;
    hX -= 24;
    nextLoadBtn.setBounds(hX, 16, 24, 24);

    hX -= 4;
    hX -= 24;
    prevLoadBtn.setBounds(hX, 16, 24, 24);

    hX -= 6;
    hX -= 64;
    loadButton.setBounds(hX, 16, 64, 24);

    hX -= 8;
    hX -= 54;
    initButton.setBounds(hX, 16, 54, 24);

    // --- 1.5段目: Separation Engine Bar (全幅) ---
    int curY = kHeaderH + 2;
    int fullW = getWidth() - kMargin * 2;
    separationBar.setBounds(kMargin, curY, fullW, kSepBarH);
    curY += kSepBarH + 6;

    // --- 2段目: FullMixPreview & LayerView (50% スプリット) ---
    int halfW = (fullW - 10) / 2;

    fullMixLane.setBounds(kMargin, curY, halfW, kFullMixH + 4);
    layerLane.setBounds(kMargin + halfW + 10, curY, halfW, kFullMixH + 4);

    curY += kFullMixH + 10;

    // --- 3段目: TransientView & TonalView (50% スプリット) ---
    int laneGap = 10;
    int laneW = (fullW - laneGap) / 2;

    transientLane.setBounds(kMargin, curY, laneW, kLanesH);
    tonalLane.setBounds(kMargin + laneW + laneGap, curY, laneW, kLanesH);

    curY += kLanesH + 6;

    // --- 4段目: Card FX Rack ---
    fxRackView.setBounds(kMargin, curY, fullW, kFxH);

    // --- 最前面スマートブラウザオーバーレイ ---
    sampleBrowser.setBounds(getLocalBounds());
}

void AnatomyAudioProcessorEditor::loadAudioFile(const juce::File& file)
{
    auto reader = AudioFileLoader::openReader(file, formatManager);
    if (reader == nullptr)
        return;

    const double sr = (reader->sampleRate > 0.0) ? reader->sampleRate : 44100.0;
    const int maxAllowed = static_cast<int>(sr * 300.0); // 安全上限: 最大5分
    juce::AudioBuffer<float> buffer;
    if (!AudioFileLoader::readBufferSafe(*reader, buffer, maxAllowed, 2))
        return;

    audioProcessor.startSeparation(buffer, sr);
    audioProcessor.setLastLoadedFile(0, file);
    wasProcessing = true;
}

void AnatomyAudioProcessorEditor::navigateFullMixSample(bool isNext)
{
    auto nextFile = audioProcessor.getNeighborAudioFile(0, isNext);
    if (nextFile.existsAsFile())
        loadAudioFile(nextFile);
}