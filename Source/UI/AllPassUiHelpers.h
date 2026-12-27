#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../DSP/Effects/AllPassFilter.h"
#include "ColorPalette.h"
#include <cmath>
#include <algorithm>

/**
 * MultiplierButtonAttachment (V1.3.8)
 *
 * ×2 / ×4 の 2 ボタンを単一の AudioParameterChoice (0=x1, 1=x2, 2=x4) へ安全に同期するアタッチメント。
 * - setRadioGroupId は使わず、アクティブ中のボタンを再クリックすると両方 OFF (= ×1 復帰) になる。
 * - ScopedValueSetter による再入防止 + buttonClicked 単一発火で DAW オートメーションと完全整合。
 */
class MultiplierButtonAttachment final : private juce::Button::Listener
{
public:
    MultiplierButtonAttachment(juce::RangedAudioParameter& param,
                               juce::Button& x2Btn,
                               juce::Button& x4Btn,
                               juce::UndoManager* um = nullptr)
        : btnX2(x2Btn),
          btnX4(x4Btn),
          attachment(param, [this](float v) { updateButtonsFromParam(v); }, um)
    {
        btnX2.setClickingTogglesState(true);
        btnX4.setClickingTogglesState(true);
        btnX2.addListener(this);
        btnX4.addListener(this);
        attachment.sendInitialUpdate();
    }

    ~MultiplierButtonAttachment() override
    {
        btnX2.removeListener(this);
        btnX4.removeListener(this);
    }

private:
    void buttonClicked(juce::Button* b) override
    {
        if (ignoreCallbacks) return;

        int newModeIndex = 0; // 0: x1, 1: x2, 2: x4
        if (b == &btnX2 && btnX2.getToggleState())
            newModeIndex = 1;
        else if (b == &btnX4 && btnX4.getToggleState())
            newModeIndex = 2;

        updateButtonsFromParam(static_cast<float>(newModeIndex));
        attachment.setValueAsCompleteGesture(static_cast<float>(newModeIndex));
    }

    void updateButtonsFromParam(float newValue)
    {
        const juce::ScopedValueSetter<bool> guard(ignoreCallbacks, true);
        const int idx = juce::roundToInt(newValue);
        btnX2.setToggleState(idx == 1, juce::dontSendNotification);
        btnX4.setToggleState(idx == 2, juce::dontSendNotification);
    }

    juce::Button& btnX2;
    juce::Button& btnX4;
    juce::ParameterAttachment attachment;
    bool ignoreCallbacks = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MultiplierButtonAttachment)
};

/**
 * GroupDelayView (V1.3.8 — Direct2D 最適化・閉形式群遅延カーブビューア)
 *
 * FFT 解析を使わず、AllPassFilter の厳密閉形式 τ_{g,N}(f) から対数周波数軸 (20Hz..20kHz) の
 * 群遅延カーブを juce::Path キャッシュとして直接描画する。
 * パラメータ変化時とリサイズ時のみ Path を再構築し、paint() は超軽量。
 */
class GroupDelayView final : public juce::Component
{
public:
    GroupDelayView()
    {
        setBufferedToImage(false); // Direct2D でのテクスチャ同期オーバーヘッドを回避
        setInterceptsMouseClicks(false, false);
    }

    void setParameters(float freqHz, int baseAmount, float pinchQ, int modeIndex, juce::Colour accentColour)
    {
        const bool changed = (std::abs(freqHz - curFreq) > 0.05f)
                          || (baseAmount != curAmount)
                          || (std::abs(pinchQ - curPinch) > 0.0005f)
                          || (modeIndex != curMode)
                          || (accentColour != accent);
        if (!changed)
            return;

        curFreq   = freqHz;
        curAmount = baseAmount;
        curPinch  = pinchQ;
        curMode   = modeIndex;
        accent    = accentColour;
        rebuildPath();
        repaint();
    }

    void resized() override
    {
        rebuildPath();
    }

    void paint(juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        if (area.getWidth() < 20.0f || area.getHeight() < 20.0f)
            return;

        AnatomyDraw::drawRecessedWell(g, area, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(area.reduced(0.5f), 4.5f, 0.9f);
        AnatomyDraw::drawCornerReticles(g, area.reduced(3.5f), accent.withAlpha(0.32f), 4.5f);

        const auto plot = getPlotRect();

        // 対数周波数グリッド (50, 100, 200, 500, 1k, 2k, 5k, 10k)
        static constexpr double kGridFreqs[] = { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 };
        g.setColour(AnatomyColors::grid.withAlpha(0.75f));
        for (double f : kGridFreqs)
        {
            const float gx = freqToX(f, plot);
            g.drawVerticalLine(static_cast<int>(std::round(gx)), plot.getY(), plot.getBottom());
        }
        g.drawHorizontalLine(static_cast<int>(std::round(plot.getCentreY())), plot.getX(), plot.getRight());

        // カットオフ周波数縦マーカー
        const float fcX = freqToX(static_cast<double>(curFreq), plot);
        g.setColour(accent.withAlpha(0.50f));
        g.drawVerticalLine(static_cast<int>(std::round(fcX)), plot.getY(), plot.getBottom());

        // 群遅延カーブ塗りつぶし + グロー + ストローク
        if (!fillPath.isEmpty())
        {
            juce::ColourGradient grad(accent.withAlpha(0.30f), 0.0f, plot.getY(),
                                      accent.withAlpha(0.03f), 0.0f, plot.getBottom(), false);
            g.setGradientFill(grad);
            g.fillPath(fillPath);
        }
        if (!curvePath.isEmpty())
        {
            g.setColour(accent.withAlpha(0.24f));
            g.strokePath(curvePath, juce::PathStrokeType(3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(AnatomyColors::emphasisColour(accent, 0.16f));
            g.strokePath(curvePath, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // 下部周波数目盛りラベル
        g.setFont(AnatomyColors::monoFont(7.6f, false));
        g.setColour(AnatomyColors::textDim.withAlpha(0.78f));
        auto drawFreqLbl = [&](double f, const char* txt) {
            const float lx = freqToX(f, plot);
            g.drawText(txt, static_cast<int>(lx) - 16, static_cast<int>(plot.getBottom()) + 1, 32, 11,
                       juce::Justification::centred, false);
        };
        drawFreqLbl(50.0, "50");
        drawFreqLbl(100.0, "100");
        drawFreqLbl(500.0, "500");
        drawFreqLbl(1000.0, "1k");
        drawFreqLbl(5000.0, "5k");
        drawFreqLbl(10000.0, "10k");

        // 上部 HUD: タイトル / 段数 / ピーク群遅延
        const int mult = AllPassFilter::modeIndexToMultiplier(curMode);
        const int totalStages = std::clamp(curAmount * mult, 0, AllPassFilter::MaxStages);
        const juce::String modeStr = (mult == 4) ? "x4" : ((mult == 2) ? "x2" : "x1");

        juce::String peakStr;
        if (peakDelayMs >= 1000.0)
            peakStr = juce::String(peakDelayMs / 1000.0, 2) + "s";
        else if (peakDelayMs >= 10.0)
            peakStr = juce::String(peakDelayMs, 1) + "ms";
        else
            peakStr = juce::String(peakDelayMs, 2) + "ms";

        g.setFont(AnatomyColors::monoFont(7.8f, true));
        g.setColour(AnatomyColors::emphasisColour(AnatomyColors::textDim, 0.12f));
        g.drawText("GROUP DELAY // AP", static_cast<int>(area.getX()) + 7, static_cast<int>(area.getY()) + 2, 112, 12,
                   juce::Justification::centredLeft, false);

        g.setColour(AnatomyColors::emphasisColour(accent, 0.15f));
        const juce::String stats = juce::String(totalStages) + "STG(" + modeStr + ") PK " + peakStr;
        g.drawText(stats, static_cast<int>(area.getX()) + 100, static_cast<int>(area.getY()) + 2,
                   static_cast<int>(area.getWidth()) - 107, 12,
                   juce::Justification::centredRight, true);
    }

private:
    static constexpr double kMinFreq = 20.0;
    static constexpr double kMaxFreq = 20000.0;

    juce::Rectangle<float> getPlotRect() const noexcept
    {
        return getLocalBounds().toFloat().withTrimmedLeft(8.0f).withTrimmedRight(8.0f)
                                         .withTrimmedTop(17.0f).withTrimmedBottom(13.0f);
    }

    static float freqToX(double freqHz, const juce::Rectangle<float>& plot) noexcept
    {
        const double f = std::clamp(freqHz, kMinFreq, kMaxFreq);
        const double norm = std::log(f / kMinFreq) / std::log(kMaxFreq / kMinFreq);
        return plot.getX() + static_cast<float>(norm) * plot.getWidth();
    }

    void rebuildPath()
    {
        curvePath.clear();
        fillPath.clear();

        const auto plot = getPlotRect();
        if (plot.getWidth() < 8.0f || plot.getHeight() < 8.0f)
            return;

        const int mult = AllPassFilter::modeIndexToMultiplier(curMode);
        const int totalStages = std::clamp(curAmount * mult, 0, AllPassFilter::MaxStages);
        peakDelayMs = AllPassFilter::computeMaxGroupDelaySec(totalStages, curFreq, curPinch) * 1000.0;

        constexpr int kPoints = 192;
        const double logRatio = std::log(kMaxFreq / kMinFreq);

        // ピークが大きくても見やすい適応対数/正規化 Y スケール (0ms -> 底辺, max -> 上端 90%)
        const double yCeilMs = std::max(1.0, peakDelayMs * 1.12);
        const bool useLogY = (yCeilMs > 40.0);

        auto delayToY = [&](double delayMs) -> float {
            double norm = 0.0;
            if (totalStages > 0 && delayMs > 0.0)
            {
                if (useLogY)
                    norm = std::log1p(delayMs) / std::log1p(yCeilMs);
                else
                    norm = delayMs / yCeilMs;
            }
            norm = std::clamp(norm, 0.0, 1.0);
            return plot.getBottom() - static_cast<float>(norm) * plot.getHeight();
        };

        for (int i = 0; i < kPoints; ++i)
        {
            const double u = static_cast<double>(i) / static_cast<double>(kPoints - 1);
            const double f = kMinFreq * std::exp(u * logRatio);
            const double gdMs = static_cast<double>(totalStages)
                              * AllPassFilter::computeStageGroupDelaySec(f, curFreq, curPinch)
                              * 1000.0;

            const float px = plot.getX() + static_cast<float>(u) * plot.getWidth();
            const float py = delayToY(gdMs);

            if (i == 0)
            {
                curvePath.startNewSubPath(px, py);
                fillPath.startNewSubPath(px, plot.getBottom());
                fillPath.lineTo(px, py);
            }
            else
            {
                curvePath.lineTo(px, py);
                fillPath.lineTo(px, py);
            }
        }

        fillPath.lineTo(plot.getRight(), plot.getBottom());
        fillPath.closeSubPath();
    }

    float curFreq   = 200.0f;
    int   curAmount = 8;
    float curPinch  = 0.707f;
    int   curMode   = 0;
    double peakDelayMs = 0.0;
    juce::Colour accent = AnatomyColors::accentFull;

    juce::Path curvePath;
    juce::Path fillPath;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GroupDelayView)
};
