// ==========================================
// File: FxVisualizers.h
// ANATOMY Precision Acoustic Lab: 全 FX 統一・純粋数式計器ビジュアライザ (DSP 非干渉)
// - Saturation (10種伝達曲線)
// - BitCrusher (量子化階段 & ダウンサンプル波形)
// - Noise Generator (スペクトル傾斜 + AD エンベロープ)
// - OTT Multiband (3バンド Up/Down ダイナミクスマップ)
// - Glue Compressor (dB 入出力ニー特性)
// - Limiter (Limit/Clip シーリング伝達曲線)
// - Transient Shaper (Attack/Sustain エンベロープ変形図)
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "ColorPalette.h"
#include <cmath>
#include <array>
#include <algorithm>

class FxMeterDisplay final : public juce::Component
{
public:
    struct State
    {
        int fxType = -1; // 0..6 (7 は専用 GroupDelayView を使用)
        juce::Colour accent { 0xff2ef2d6 };
        std::array<float, 12> p {}; // FX 固有のスナップショット値
        int modeA = 0;              // SatType / NoiseType / LimMode / OttStage
        int modeB = 0;              // OttSelectedBand
        bool flagA = false;         // OttShowBands

        // リアルタイム動的メータリング値 (UI スムージング済み)
        std::array<float, 3> liveEnvDb  { { -60.0f, -60.0f, -60.0f } };
        std::array<float, 3> liveGainDb { { 0.0f, 0.0f, 0.0f } };

        bool operator==(const State& o) const noexcept
        {
            if (fxType != o.fxType || accent != o.accent || modeA != o.modeA || modeB != o.modeB || flagA != o.flagA)
                return false;
            for (size_t i = 0; i < p.size(); ++i)
                if (std::abs(p[i] - o.p[i]) > 1.0e-4f)
                    return false;
            for (size_t i = 0; i < 3; ++i)
                if (std::abs(liveEnvDb[i] - o.liveEnvDb[i]) > 0.05f
                    || std::abs(liveGainDb[i] - o.liveGainDb[i]) > 0.05f)
                    return false;
            return true;
        }
    };

    FxMeterDisplay()
    {
        setInterceptsMouseClicks(false, false);
        setBufferedToImage(false);
    }

    void updateState(const State& next)
    {
        if (next == state)
            return;
        state = next;
        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        if (bounds.getWidth() < 40.0f || bounds.getHeight() < 32.0f)
            return;

        // 共通リセスド計器槽 + コーナー照準
        AnatomyDraw::drawRecessedWell(g, bounds, 4.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), 4.5f, 0.9f);
        AnatomyDraw::drawCornerReticles(g, bounds.reduced(3.5f), state.accent.withAlpha(0.32f), 4.5f);

        const auto plot = bounds.reduced(7.0f, 15.0f).withTrimmedBottom(-7.0f);
        if (plot.getWidth() < 20.0f || plot.getHeight() < 16.0f)
            return;

        switch (state.fxType)
        {
            case 0: drawSaturation(g, bounds, plot); break;
            case 1: drawBitCrusher(g, bounds, plot); break;
            case 2: drawNoise(g, bounds, plot);      break;
            case 3: drawOtt(g, bounds, plot);        break;
            case 4: drawGlue(g, bounds, plot);       break;
            case 5: drawLimiter(g, bounds, plot);    break;
            case 6: drawTransientShaper(g, bounds, plot); break;
            default: break;
        }
    }

private:
    void drawHeaderHud(juce::Graphics& g, juce::Rectangle<float> bounds,
                       const juce::String& title, const juce::String& rightMetric) const
    {
        g.setFont(AnatomyColors::monoFont(7.8f, true));
        g.setColour(AnatomyColors::emphasisColour(AnatomyColors::textDim, 0.12f));
        g.drawText(title, static_cast<int>(bounds.getX()) + 7, static_cast<int>(bounds.getY()) + 2,
                   120, 12, juce::Justification::centredLeft, false);

        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.15f));
        g.drawText(rightMetric, static_cast<int>(bounds.getX()) + 7, static_cast<int>(bounds.getY()) + 2,
                   static_cast<int>(bounds.getWidth()) - 14, 12, juce::Justification::centredRight, true);
    }

    static float evalSaturationSample(float x, int type, float driveGain) noexcept
    {
        const float u = x * driveGain;
        switch (type)
        {
            case 0: return std::tanh(u); // Soft Tanh
            case 1: return juce::jlimit(-1.0f, 1.0f, u); // Hard Clip
            case 2: return (u >= 0.0f) ? std::tanh(u * 1.15f) : (std::tanh(u * 0.72f) * 0.92f); // Triode asym
            case 3: return std::tanh(u * 0.85f) + 0.08f * std::tanh(u * 2.4f); // Tape
            case 4: return std::tanh(u) * (1.0f - 0.12f * std::exp(-u * u)); // Transformer
            case 5: return (u >= 0.0f) ? (u / (1.0f + u)) : (u / (1.0f - 0.65f * u)); // JFET
            case 6: return std::atan(u * 1.35f) * (2.0f / juce::MathConstants<float>::pi); // BJT
            case 7: return std::sin(u * 1.6f); // Wavefold
            case 8: return juce::jlimit(-1.0f, 1.0f, std::tanh(u) + 0.22f * std::tanh(u * 3.0f)); // Exciter
            case 9:
            default:
            {
                const float c = juce::jlimit(-1.5f, 1.5f, u);
                return juce::jlimit(-1.0f, 1.0f, c - (c * c * c) / 3.375f); // Cubic
            }
        }
    }

    void drawSaturation(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float driveG  = std::max(1.0f, state.p[0]);
        const float trimDb  = state.p[1];
        const float mix     = juce::jlimit(0.0f, 1.0f, state.p[3]);
        const float trimG   = std::pow(10.0f, trimDb / 20.0f);

        static const char* kNames[10] = { "TANH", "HARD", "TRIODE", "TAPE", "XFORM", "JFET", "BJT", "FOLD", "EXCIT", "CUBIC" };
        const int idx = juce::jlimit(0, 9, state.modeA);
        drawHeaderHud(g, bounds, "TRANSFER // " + juce::String(kNames[idx]),
                      "DRV x" + juce::String(driveG, 1));

        // クロス軸 + 1:1 リニア基準線
        const float cx = plot.getCentreX();
        const float cy = plot.getCentreY();
        g.setColour(AnatomyColors::grid);
        g.drawHorizontalLine(static_cast<int>(cy), plot.getX(), plot.getRight());
        g.drawVerticalLine(static_cast<int>(cx), plot.getY(), plot.getBottom());

        const float dash[2] = { 2.5f, 3.0f };
        g.setColour(AnatomyColors::textDim.withAlpha(0.32f));
        g.drawDashedLine(juce::Line<float>(plot.getX(), plot.getBottom(), plot.getRight(), plot.getY()), dash, 2, 0.9f);

        juce::Path curve;
        constexpr int kPts = 96;
        for (int i = 0; i <= kPts; ++i)
        {
            const float nx = -1.0f + 2.0f * (static_cast<float>(i) / static_cast<float>(kPts));
            const float wet = evalSaturationSample(nx, idx, driveG) * trimG;
            const float yVal = juce::jlimit(-1.05f, 1.05f, nx * (1.0f - mix) + wet * mix);
            const float px = plot.getX() + (nx * 0.5f + 0.5f) * plot.getWidth();
            const float py = cy - yVal * (plot.getHeight() * 0.46f);
            if (i == 0) curve.startNewSubPath(px, py);
            else        curve.lineTo(px, py);
        }

        g.setColour(state.accent.withAlpha(0.24f));
        g.strokePath(curve, juce::PathStrokeType(3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.16f));
        g.strokePath(curve, juce::PathStrokeType(1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void drawBitCrusher(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float bits = juce::jlimit(1.0f, 24.0f, state.p[0]);
        const float down = juce::jlimit(1.0f, 64.0f, state.p[1]);
        const float mix  = juce::jlimit(0.0f, 1.0f, state.p[3]);

        drawHeaderHud(g, bounds, "QUANTIZE // S&H",
                      juce::String(bits, 1) + "b  /" + juce::String(static_cast<int>(std::round(down))));

        const float cy = plot.getCentreY();
        const float amp = plot.getHeight() * 0.44f;
        g.setColour(AnatomyColors::grid);
        g.drawHorizontalLine(static_cast<int>(cy), plot.getX(), plot.getRight());

        // 原音リファレンスサイン (薄点線)
        juce::Path refPath, crushPath;
        constexpr int kPts = 128;
        const float levels = std::pow(2.0f, std::min(bits, 12.0f)) * 0.5f;
        const int holdStep = std::max(1, static_cast<int>(std::round(down * 0.55f)));

        float heldVal = 0.0f;
        for (int i = 0; i <= kPts; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(kPts);
            const float px = plot.getX() + u * plot.getWidth();
            const float orig = std::sin(u * juce::MathConstants<float>::twoPi);

            if (i % holdStep == 0)
            {
                const float q = (levels >= 1.0f) ? (std::round(orig * levels) / levels) : (orig >= 0.0f ? 1.0f : -1.0f);
                heldVal = juce::jlimit(-1.0f, 1.0f, orig * (1.0f - mix) + q * mix);
            }

            const float pyRef = cy - orig * amp;
            const float pyCr  = cy - heldVal * amp;
            if (i == 0)
            {
                refPath.startNewSubPath(px, pyRef);
                crushPath.startNewSubPath(px, pyCr);
            }
            else
            {
                refPath.lineTo(px, pyRef);
                crushPath.lineTo(px, pyCr);
            }
        }

        g.setColour(AnatomyColors::textDim.withAlpha(0.32f));
        g.strokePath(refPath, juce::PathStrokeType(1.0f));

        g.setColour(state.accent.withAlpha(0.24f));
        g.strokePath(crushPath, juce::PathStrokeType(3.0f));
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.16f));
        g.strokePath(crushPath, juce::PathStrokeType(1.4f));
    }

    void drawNoise(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float decayMs  = std::max(1.0f, state.p[0]);
        const float attackMs = std::max(0.0f, state.p[2]);
        const float bpFreq   = juce::jlimit(40.0f, 18000.0f, state.p[3]);

        static const char* kNoiseNames[4] = { "WHITE", "PINK", "BROWN", "BLUE" };
        const int nt = juce::jlimit(0, 3, state.modeA);
        drawHeaderHud(g, bounds, "NOISE // " + juce::String(kNoiseNames[nt]),
                      "BP " + (bpFreq >= 1000.0f ? (juce::String(bpFreq * 0.001f, 1) + "k") : juce::String(static_cast<int>(bpFreq))));

        // 1. 背景スペクトル傾斜バー (18本)
        constexpr int kBars = 18;
        const float barGap = 2.0f;
        const float barW = (plot.getWidth() - barGap * (kBars - 1)) / static_cast<float>(kBars);
        const float bpNorm = std::log10(bpFreq / 40.0f) / std::log10(18000.0f / 40.0f);

        for (int i = 0; i < kBars; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(kBars - 1);
            float slope = 0.65f;
            if (nt == 1)      slope = 0.90f - 0.50f * u;       // Pink (-3dB/oct)
            else if (nt == 2) slope = 0.95f - 0.80f * u;       // Brown (-6dB/oct)
            else if (nt == 3) slope = 0.25f + 0.68f * u;       // Blue (+3dB/oct)

            const float bpBell = 0.35f + 0.65f * std::exp(-std::pow((u - bpNorm) * 4.0f, 2.0f));
            const float hNorm = juce::jlimit(0.08f, 0.95f, slope * bpBell);
            const float bh = hNorm * plot.getHeight();
            const float bx = plot.getX() + static_cast<float>(i) * (barW + barGap);

            g.setColour(state.accent.withAlpha(0.24f));
            g.fillRoundedRectangle(bx, plot.getBottom() - bh, barW, bh, 1.0f);
        }

        // 2. 前面 Attack / Decay エンベロープライン
        const float totalRef = std::max(50.0f, attackMs + decayMs * 1.4f);
        juce::Path envPath;
        constexpr int kPts = 80;
        for (int i = 0; i <= kPts; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(kPts);
            const float tMs = u * totalRef;
            float env = 0.0f;
            if (attackMs > 0.2f && tMs < attackMs)
                env = tMs / attackMs;
            else
                env = std::exp(-(std::max(0.0f, tMs - attackMs)) / std::max(2.0f, decayMs * 0.45f));

            const float px = plot.getX() + u * plot.getWidth();
            const float py = plot.getBottom() - juce::jlimit(0.0f, 1.0f, env) * (plot.getHeight() * 0.92f);
            if (i == 0) envPath.startNewSubPath(px, py);
            else        envPath.lineTo(px, py);
        }
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.18f));
        g.strokePath(envPath, juce::PathStrokeType(1.5f));
    }

    void drawOtt(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        // p[0..2] = Up (0..100%), p[3..5] = Down (0..100%), p[6..8] = Gain (-24..+24dB), p[9] = Depth (0..1)
        const float depth = juce::jlimit(0.0f, 1.0f, state.p[9]);
        const juce::String stStr = (state.modeA == 0) ? "STAGE 1" : "STAGE 2";
        drawHeaderHud(g, bounds, "OTT 3-BAND // " + stStr,
                      "MIX " + juce::String(static_cast<int>(std::round(depth * 100.0f))) + "%");

        const float gap = 6.0f;
        const float bw = (plot.getWidth() - gap * 2.0f) / 3.0f;
        static const char* kBandLbl[3] = { "LOW", "MID", "HIGH" };
        const juce::Colour bandCols[3] = { AnatomyColors::accentTransient, AnatomyColors::accentFull, AnatomyColors::accentTonal };

        for (int b = 0; b < 3; ++b)
        {
            const float bx = plot.getX() + static_cast<float>(b) * (bw + gap);
            const bool sel = state.flagA && (state.modeB == b);
            const juce::Colour col = sel ? AnatomyColors::emphasisColour(state.accent, 0.18f) : bandCols[b];

            const float upNorm   = juce::jlimit(0.0f, 1.0f, state.p[(size_t)b] / 100.0f);
            const float dnNorm   = juce::jlimit(0.0f, 1.0f, state.p[(size_t)(b + 3)] / 100.0f);
            const float gainNorm = juce::jlimit(-1.0f, 1.0f, state.p[(size_t)(b + 6)] / 24.0f);

            const float envDb  = juce::jlimit(-60.0f, 0.0f, state.liveEnvDb[(size_t)b]);
            const float envNorm = juce::jlimit(0.0f, 1.0f, (envDb + 60.0f) / 60.0f);
            const float dynDb  = juce::jlimit(-24.0f, 24.0f, state.liveGainDb[(size_t)b]);

            const juce::Rectangle<float> slot(bx, plot.getY(), bw, plot.getHeight());
            g.setColour(sel ? col.withAlpha(0.14f) : AnatomyColors::knobTrack.withAlpha(0.24f));
            g.fillRoundedRectangle(slot, 3.0f);
            g.setColour(sel ? col.withAlpha(0.85f) : AnatomyColors::panelLine);
            g.drawRoundedRectangle(slot, 3.0f, sel ? 1.15f : 0.7f);

            // 上下の内部描画領域 (下部 12px はバンド名/リアルタイム値ラベル)
            const float innerTop = plot.getY() + 3.0f;
            const float innerBtm = plot.getBottom() - 13.0f;
            const float innerH = std::max(14.0f, innerBtm - innerTop);
            const float innerMid = (innerTop + innerBtm) * 0.5f;
            const float halfH = innerH * 0.46f;

            // 静的設定の薄いレンジ背景 (Up / Down depth)
            const float cfgDnH = dnNorm * halfH;
            const float cfgUpH = upNorm * halfH;
            g.setColour(col.withAlpha(0.14f));
            g.fillRoundedRectangle(bx + 12.0f, innerTop, bw - 16.0f, cfgDnH, 1.5f);
            g.fillRoundedRectangle(bx + 12.0f, innerBtm - cfgUpH, bw - 16.0f, cfgUpH, 1.5f);

            // 左側: リアルタイム入力 RMS メーター縦バー
            const float inBarX = bx + 4.0f;
            const float inBarW = 5.0f;
            g.setColour(AnatomyColors::scopeBg);
            g.fillRoundedRectangle(inBarX, innerTop, inBarW, innerH, 1.5f);
            if (envNorm > 0.01f)
            {
                const float eh = innerH * envNorm;
                g.setColour(AnatomyColors::emphasisColour(col, 0.18f).withAlpha(0.92f));
                g.fillRoundedRectangle(inBarX, innerBtm - eh, inBarW, eh, 1.5f);
            }

            // 中央ゼロ基準線 (ゲイン変化メーター)
            const float gAreaX = bx + 12.0f;
            const float gAreaW = std::max(10.0f, bw - 16.0f);
            g.setColour(AnatomyColors::grid);
            g.drawHorizontalLine(static_cast<int>(innerMid), gAreaX, gAreaX + gAreaW);

            // 動的ゲイン変化バー (上=ブースト/Upward, 下=リダクション/Downward)
            if (std::abs(dynDb) > 0.05f)
            {
                const float magNorm = juce::jlimit(0.0f, 1.0f, std::abs(dynDb) / 24.0f);
                const float barH = std::max(2.0f, magNorm * (innerH * 0.48f));
                const bool isBoost = (dynDb > 0.0f);
                const juce::Colour dynCol = isBoost ? AnatomyColors::emphasisColour(col, 0.22f) : AnatomyColors::rose;
                g.setColour(dynCol.withAlpha(0.32f));
                g.fillRoundedRectangle(gAreaX, isBoost ? (innerMid - barH) : innerMid, gAreaW, barH, 1.5f);
                g.setColour(dynCol);
                g.fillRoundedRectangle(gAreaX, isBoost ? (innerMid - barH) : (innerMid + barH - 2.0f), gAreaW, 2.0f, 1.0f);
            }

            // バンドメイクアップゲイン水平ティック
            const float gainY = innerMid - gainNorm * (innerH * 0.42f);
            g.setColour(AnatomyColors::text.withAlpha(0.88f));
            g.drawLine(gAreaX, gainY, gAreaX + gAreaW, gainY, 1.2f);

            // 下部ラベル: アクティブ時はリアルタイム dB 変化量、無音時は LOW/MID/HIGH
            g.setFont(AnatomyColors::monoFont(7.4f, true));
            if (std::abs(dynDb) >= 0.2f)
            {
                const juce::String dStr = (dynDb > 0.0f ? "+" : "") + juce::String(dynDb, 1);
                g.setColour(dynDb > 0.0f ? AnatomyColors::emphasisColour(col, 0.18f) : AnatomyColors::rose);
                g.drawText(dStr, static_cast<int>(bx), static_cast<int>(plot.getBottom()) - 11,
                           static_cast<int>(bw), 10, juce::Justification::centred, false);
            }
            else
            {
                g.setColour(sel ? col : AnatomyColors::textDim);
                g.drawText(kBandLbl[b], static_cast<int>(bx), static_cast<int>(plot.getBottom()) - 11,
                           static_cast<int>(bw), 10, juce::Justification::centred, false);
            }
        }
    }

    void drawGlue(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float thrDb  = juce::jlimit(-40.0f, 0.0f, state.p[0]);
        const float ratio  = std::max(1.0f, state.p[1]);
        const float mkpDb  = juce::jlimit(-12.0f, 12.0f, state.p[4]);
        const float liveEnv = juce::jlimit(-48.0f, 0.0f, state.liveEnvDb[0]);
        const float liveGr  = juce::jlimit(-24.0f, 0.0f, state.liveGainDb[0]);

        const juce::String rightHud = (liveGr <= -0.05f)
            ? ("GR " + juce::String(liveGr, 1) + "dB")
            : (juce::String(thrDb, 1) + "dB  " + juce::String(ratio, 1) + ":1");
        drawHeaderHud(g, bounds, "COMP // GLUE", rightHud);

        // 右端に専用 GR バーメーターを分離配置
        const float grStripW = 14.0f;
        const auto curvePlot = plot.withTrimmedRight(grStripW + 6.0f);
        const auto grBarRect = juce::Rectangle<float>(curvePlot.getRight() + 6.0f, curvePlot.getY(), grStripW, curvePlot.getHeight());

        // 1:1 リファレンス
        const float dash[2] = { 2.5f, 3.0f };
        g.setColour(AnatomyColors::textDim.withAlpha(0.32f));
        g.drawDashedLine(juce::Line<float>(curvePlot.getX(), curvePlot.getBottom(), curvePlot.getRight(), curvePlot.getY()), dash, 2, 0.9f);

        auto dbToX = [&](float db) { return curvePlot.getX() + ((db + 48.0f) / 48.0f) * curvePlot.getWidth(); };
        auto dbToY = [&](float db) { return curvePlot.getBottom() - juce::jlimit(0.0f, 1.0f, (db + 48.0f) / 48.0f) * curvePlot.getHeight(); };

        // 実際の GlueCompressor と同様のハードニー + Makeup 表示
        juce::Path curve;
        constexpr int kPts = 80;
        for (int i = 0; i <= kPts; ++i)
        {
            const float inDb = -48.0f + 48.0f * (static_cast<float>(i) / static_cast<float>(kPts));
            float outDb = inDb;
            if (inDb > thrDb)
                outDb = thrDb + (inDb - thrDb) / ratio;
            outDb = juce::jlimit(-48.0f, 0.0f, outDb + mkpDb * 0.5f);

            const float px = dbToX(inDb);
            const float py = dbToY(outDb);
            if (i == 0) curve.startNewSubPath(px, py);
            else        curve.lineTo(px, py);
        }

        const float tx = dbToX(thrDb);
        g.setColour(state.accent.withAlpha(0.30f));
        g.drawVerticalLine(static_cast<int>(std::round(tx)), curvePlot.getY(), curvePlot.getBottom());

        g.setColour(state.accent.withAlpha(0.24f));
        g.strokePath(curve, juce::PathStrokeType(3.2f));
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.16f));
        g.strokePath(curve, juce::PathStrokeType(1.5f));

        // リアルタイム動作点 + GR 差分ライン
        if (liveEnv > -47.5f)
        {
            const float ox = dbToX(liveEnv);
            const float oyDry = dbToY(liveEnv);
            const float outDb = juce::jlimit(-48.0f, 0.0f, liveEnv + liveGr + mkpDb * 0.5f);
            const float oyWet = dbToY(outDb);

            if (liveGr <= -0.1f)
            {
                g.setColour(AnatomyColors::rose.withAlpha(0.75f));
                g.drawLine(ox, oyDry, ox, oyWet, 1.8f);
            }
            g.setColour(state.accent.withAlpha(0.38f));
            g.fillEllipse(ox - 5.5f, oyWet - 5.5f, 11.0f, 11.0f);
            g.setColour(liveGr <= -0.2f ? AnatomyColors::emphasisColour(AnatomyColors::rose, 0.18f) : AnatomyColors::text);
            g.fillEllipse(ox - 2.8f, oyWet - 2.8f, 5.6f, 5.6f);
        }

        // 右端 GR 垂直バーメーター (上から下に伸びる赤/アンバー系)
        drawVerticalGrMeter(g, grBarRect, liveGr, 24.0f);
    }

    void drawLimiter(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float inGain = juce::jlimit(0.0f, 24.0f, state.p[0]);
        const float ceilDb = juce::jlimit(-24.0f, 0.0f, state.p[1]);
        const bool isClip  = (state.modeA == 1);
        const float liveIn = juce::jlimit(-36.0f, 0.0f, state.liveEnvDb[0]);
        const float liveGr = juce::jlimit(-24.0f, 0.0f, state.liveGainDb[0]);

        const juce::String rightHud = (liveGr <= -0.05f)
            ? ("GR " + juce::String(liveGr, 1) + "dB")
            : ("CEIL " + juce::String(ceilDb, 1) + "dB");
        drawHeaderHud(g, bounds, isClip ? "CLIPPER // HARD" : "LIMITER // BRICKWALL", rightHud);

        const float grStripW = 14.0f;
        const auto curvePlot = plot.withTrimmedRight(grStripW + 6.0f);
        const auto grBarRect = juce::Rectangle<float>(curvePlot.getRight() + 6.0f, curvePlot.getY(), grStripW, curvePlot.getHeight());

        const float dash[2] = { 2.5f, 3.0f };
        g.setColour(AnatomyColors::textDim.withAlpha(0.32f));
        g.drawDashedLine(juce::Line<float>(curvePlot.getX(), curvePlot.getBottom(), curvePlot.getRight(), curvePlot.getY()), dash, 2, 0.9f);

        auto dbToX = [&](float db) { return curvePlot.getX() + ((db + 36.0f) / 36.0f) * curvePlot.getWidth(); };
        auto dbToY = [&](float db) { return curvePlot.getBottom() - juce::jlimit(0.0f, 1.0f, (db + 36.0f) / 36.0f) * curvePlot.getHeight(); };

        const float cy = dbToY(ceilDb);
        g.setColour(AnatomyColors::rose.withAlpha(0.55f));
        g.drawHorizontalLine(static_cast<int>(std::round(cy)), curvePlot.getX(), curvePlot.getRight());

        const float ceilLin = std::pow(10.0f, ceilDb / 20.0f);
        const float kneeThresh = ceilLin * 0.80f;
        const float kneeRange  = ceilLin - kneeThresh;
        const float clampLimit = kneeThresh + 2.0f * kneeRange;

        juce::Path curve;
        constexpr int kPts = 80;
        for (int i = 0; i <= kPts; ++i)
        {
            const float inDb = -36.0f + 36.0f * (static_cast<float>(i) / static_cast<float>(kPts));
            const float drivenDb = inDb + inGain;
            float outDb = drivenDb;
            if (isClip)
            {
                const float absIn = std::pow(10.0f, drivenDb / 20.0f);
                if (absIn >= clampLimit)
                    outDb = ceilDb;
                else if (absIn > kneeThresh)
                {
                    const float diff = absIn - kneeThresh;
                    const float clipped = absIn - (diff * diff) / (4.0f * kneeRange);
                    outDb = (clipped > 1.0e-5f) ? (20.0f * std::log10(clipped)) : -36.0f;
                }
            }
            else
            {
                outDb = std::min(ceilDb, drivenDb);
            }
            const float px = dbToX(inDb);
            const float py = dbToY(outDb);
            if (i == 0) curve.startNewSubPath(px, py);
            else        curve.lineTo(px, py);
        }

        g.setColour(state.accent.withAlpha(0.24f));
        g.strokePath(curve, juce::PathStrokeType(3.2f));
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.16f));
        g.strokePath(curve, juce::PathStrokeType(1.5f));

        // リアルタイム動作点ドット
        if (liveIn > -35.5f)
        {
            const float ox = dbToX(liveIn);
            const float drivenDb = liveIn + inGain;
            const float outDb = std::min(ceilDb, juce::jlimit(-36.0f, 0.0f, drivenDb + liveGr));
            const float oy = dbToY(outDb);

            if (liveGr <= -0.1f)
            {
                g.setColour(AnatomyColors::rose.withAlpha(0.75f));
                g.drawLine(ox, dbToY(std::min(0.0f, drivenDb)), ox, oy, 1.8f);
            }
            g.setColour(state.accent.withAlpha(0.36f));
            g.fillEllipse(ox - 5.5f, oy - 5.5f, 11.0f, 11.0f);
            g.setColour(liveGr <= -0.2f ? AnatomyColors::emphasisColour(AnatomyColors::rose, 0.18f) : AnatomyColors::text);
            g.fillEllipse(ox - 2.8f, oy - 2.8f, 5.6f, 5.6f);
        }

        // 右端 GR 垂直バーメーター (上から下へ)
        drawVerticalGrMeter(g, grBarRect, liveGr, 24.0f);
    }

    static void drawVerticalGrMeter(juce::Graphics& g, juce::Rectangle<float> r, float grDb, float maxRangeDb)
    {
        g.setColour(AnatomyColors::scopeBg);
        g.fillRoundedRectangle(r, 2.5f);
        g.setColour(AnatomyColors::panelLine);
        g.drawRoundedRectangle(r, 2.5f, 0.7f);

        const float mag = juce::jlimit(0.0f, maxRangeDb, -grDb);
        const float norm = mag / maxRangeDb;

        // 上端基準の目盛り刻み
        constexpr int kSegs = 10;
        const float gap = 1.5f;
        const float usableH = std::max(10.0f, r.getHeight() - 4.0f);
        const float segH = (usableH - gap * (kSegs - 1)) / static_cast<float>(kSegs);

        for (int i = 0; i < kSegs; ++i)
        {
            const float thr = static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const bool lit = (norm >= thr - (0.5f / kSegs)) && (mag >= 0.1f);
            const float sy = r.getY() + 2.0f + static_cast<float>(i) * (segH + gap);
            const juce::Colour col = (i >= 6) ? AnatomyColors::rose
                                   : (i >= 3) ? AnatomyColors::peach
                                              : AnatomyColors::accentWarning;
            g.setColour(lit ? col.withAlpha(0.95f) : AnatomyColors::knobTrack.withAlpha(0.35f));
            g.fillRoundedRectangle(r.getX() + 2.0f, sy, r.getWidth() - 4.0f, segH, 1.0f);
        }
    }

    void drawTransientShaper(juce::Graphics& g, juce::Rectangle<float> bounds, juce::Rectangle<float> plot) const
    {
        const float atk = juce::jlimit(-1.0f, 1.0f, state.p[0]);
        const float sus = juce::jlimit(-1.0f, 1.0f, state.p[1]);
        const float mix = juce::jlimit(0.0f, 1.0f, state.p[2]);

        drawHeaderHud(g, bounds, "ENVELOPE // SHAPER",
                      "A " + juce::String(atk >= 0.0f ? "+" : "") + juce::String(static_cast<int>(std::round(atk * 100.0f)))
                      + "%  S " + juce::String(sus >= 0.0f ? "+" : "") + juce::String(static_cast<int>(std::round(sus * 100.0f))) + "%");

        const float btm = plot.getBottom();
        const float h = plot.getHeight();

        juce::Path origPath, shapedPath, fillPath;
        constexpr int kPts = 96;
        for (int i = 0; i <= kPts; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(kPts);
            const float px = plot.getX() + u * plot.getWidth();

            // 基準パーカッションエンベロープ (アタック部 + サステイン部)
            const float baseAtk = std::exp(-std::pow((u - 0.14f) / 0.07f, 2.0f)) * 0.60f;
            const float baseSus = (u > 0.10f) ? (0.42f * std::exp(-(u - 0.10f) * 3.0f)) : (0.42f * (u / 0.10f));
            const float orig = juce::jlimit(0.0f, 1.0f, baseAtk + baseSus);

            const float modAtk = baseAtk * std::pow(2.0f, atk * 0.85f * mix);
            const float modSus = baseSus * std::pow(2.0f, sus * 0.95f * mix);
            const float shaped = juce::jlimit(0.0f, 1.0f, modAtk + modSus);

            const float pyO = btm - orig * h * 0.92f;
            const float pyS = btm - shaped * h * 0.92f;

            if (i == 0)
            {
                origPath.startNewSubPath(px, pyO);
                shapedPath.startNewSubPath(px, pyS);
                fillPath.startNewSubPath(px, btm);
                fillPath.lineTo(px, pyS);
            }
            else
            {
                origPath.lineTo(px, pyO);
                shapedPath.lineTo(px, pyS);
                fillPath.lineTo(px, pyS);
            }
        }
        fillPath.lineTo(plot.getRight(), btm);
        fillPath.closeSubPath();

        g.setColour(state.accent.withAlpha(0.16f));
        g.fillPath(fillPath);

        g.setColour(AnatomyColors::textDim.withAlpha(0.45f));
        g.strokePath(origPath, juce::PathStrokeType(1.0f));

        g.setColour(state.accent.withAlpha(0.24f));
        g.strokePath(shapedPath, juce::PathStrokeType(3.2f));
        g.setColour(AnatomyColors::emphasisColour(state.accent, 0.16f));
        g.strokePath(shapedPath, juce::PathStrokeType(1.5f));
    }

    State state;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxMeterDisplay)
};
