// ==========================================
// File: ColorPalette.h
// ANATOMY Precision Acoustic Lab カラーテーマ & 共通テクニカル描画ヘルパー
// - デフォルト: Ableton Light (Wavetable 移植 + WCAG 視認性最適化)
// - 全12テーマ (Ableton Light / Lab Carbon / 既存10テーマ)
// - ライト / ダーク両対応のコントラスト文字色・シャーシ描画ヘルパー
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace AnatomyColors
{
    // テーマ明暗フラグ (ライトテーマ判定用)
    inline bool isLight { true };

    // 背景・基本色（テーマで書き換わる — デフォルト: Ableton Light）
    inline juce::Colour bg            { 0xffd0d1d4 };
    inline juce::Colour panel         { 0xffe0e1e4 };
    inline juce::Colour panelElevated { 0xffeaecef };
    inline juce::Colour scopeBg       { 0xffeef0f3 };
    inline juce::Colour panelLine     { 0x47141518 };
    inline juce::Colour grid          { 0x28141518 };
    inline juce::Colour text          { 0xff141518 };
    inline juce::Colour textDim       { 0xff393c43 };
    inline juce::Colour knobTrack     { 0xffa6a8ae };

    // セクション＆タグアクセント（テーマで書き換わる）
    inline juce::Colour mint          { 0xff006fb8 }; // Transient: Cyan-Blue
    inline juce::Colour pink          { 0xffc23808 }; // Tonal:     Deep Burnt Orange-Red
    inline juce::Colour lavender      { 0xffc24200 }; // FullMix:   Ableton Orange (tuned for contrast)
    inline juce::Colour peach         { 0xffb54d00 }; // Layer:     Amber-Orange (tuned for contrast)
    inline juce::Colour babyBlue      { 0xff0077b8 };
    inline juce::Colour sage          { 0xff007b94 };
    inline juce::Colour rose          { 0xffb81a2a };
    inline juce::Colour lilac         { 0xff00589c };

    // ANATOMY 固有セクションアクセント
    inline juce::Colour accentFull       { 0xffc24200 };
    inline juce::Colour accentTransient  { 0xff006fb8 };
    inline juce::Colour accentTonal      { 0xffc23808 };
    inline juce::Colour accentWarning    { 0xffb54d00 };

    // 背景色に対して確実に読める文字色を返す (WCAG 輝度判定)
    inline juce::Colour contrastTextFor(juce::Colour bgCol) noexcept
    {
        return (bgCol.getPerceivedBrightness() > 0.56f)
            ? juce::Colour(0xff111318)
            : juce::Colour(0xfff8fafc);
    }

    // テーマ明暗に応じてアクセント文字色・強調色を自然に際立たせる
    inline juce::Colour emphasisColour(juce::Colour c, float amount = 0.16f) noexcept
    {
        return isLight ? c.darker(amount) : c.brighter(amount);
    }

    // 上端微細エッジハイライト色 (ライト/ダーク両対応)
    inline juce::Colour rimHighlight(float darkAlpha, float lightAlpha = 0.55f) noexcept
    {
        return isLight ? juce::Colours::white.withAlpha(lightAlpha)
                       : juce::Colours::white.withAlpha(darkAlpha);
    }

    // 技術者マシン向け等幅＆UIフォントヘルパー
    inline juce::Font monoFont(float size, bool bold = false)
    {
        auto opts = juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), size,
                                      bold ? juce::Font::bold : juce::Font::plain);
        return juce::Font(opts);
    }

    inline juce::Font uiFont(float size, bool bold = false)
    {
        return juce::Font(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
    }

    // --- テーマ定義 (全12テーマ: 0 = Ableton Light + 1 = Lab Carbon + 既存10テーマ) ---
    struct Theme
    {
        bool light;
        juce::uint32 bg, panel, text, textDim, knobTrack;
        juce::uint32 mint, pink, lavender, peach, babyBlue, sage, rose, lilac;
    };

    inline const std::array<Theme, 12>& themes()
    {
        static const std::array<Theme, 12> t = { {
            // 0 Ableton Light (default: Wavetable 移植 Ableton Live 風ライトグレー × 高視認オレンジ＆シアンブルー)
            { true,  0xffd0d1d4, 0xffe0e1e4, 0xff141518, 0xff393c43, 0xffa6a8ae,
              0xff006fb8, 0xffc23808, 0xffc24200, 0xffb54d00, 0xff0077b8, 0xff007b94, 0xffb81a2a, 0xff00589c },
            // 1 Lab Carbon (Precision Acoustic Lab — Matte Graphite & Laser Accents)
            { false, 0xff0d0f13, 0xff151820, 0xffe8edf5, 0xff7b8499, 0xff222733,
              0xff2ef2d6, 0xffff4d8d, 0xff8c9eff, 0xffffa73b, 0xff5ce1ff, 0xff9ef0b8, 0xffff5c77, 0xffc49bff },
            // 2 Midnight (Classic ANATOMY Dark Slate & Pastel)
            { false, 0xff17141f, 0xff201c2b, 0xffe9e3f2, 0xff8d86a0, 0xff2a2536,
              0xff5eead4, 0xfff472b6, 0xffa78bfa, 0xfffb923c, 0xffaed9f7, 0xffe2f0cb, 0xffffb7b2, 0xffe0c3fc },
            // 3 Sakura (warm pink / magenta / peach / green)
            { false, 0xff1e1418, 0xff2b1c22, 0xfff3e6ec, 0xffa2888f, 0xff36272e,
              0xff4ade80, 0xfffb7185, 0xffe879f9, 0xfffdba74, 0xfff5b8cf, 0xfff0dccb, 0xffffb0ad, 0xfff0c3e6 },
            // 4 Ocean (teal / cyan / indigo / gold)
            { false, 0xff0f1720, 0xff17222f, 0xffdce9f2, 0xff7f93a2, 0xff203039,
              0xff2dd4bf, 0xff38bdf8, 0xff818cf8, 0xfffacc15, 0xff8fc9f7, 0xffbfe8e0, 0xff9fd2d8, 0xffaed0f0 },
            // 5 Forest (emerald / lime / cyan / amber)
            { false, 0xff121a14, 0xff1b2620, 0xffe4f0e6, 0xff85988c, 0xff26332c,
              0xff34d399, 0xffa3e635, 0xff22d3ee, 0xfff59e0b, 0xffaee0c9, 0xffd2f0b8, 0xffb8e0a0, 0xffcde0c3 },
            // 6 Sunset (crimson / orange / violet / yellow)
            { false, 0xff1f1512, 0xff2b1e18, 0xfff3e9e0, 0xffa08f82, 0xff362a24,
              0xfff43f5e, 0xfffb923c, 0xffc084fc, 0xfffde047, 0xfff7c98f, 0xfff0d9b8, 0xffffb0a0, 0xfff0c3c8 },
            // 7 Mono (Precision Grayscale Instrument)
            { false, 0xff111214, 0xff1a1c1f, 0xffeceef2, 0xff848994, 0xff272a30,
              0xffffffff, 0xff9ca3af, 0xffd6dae0, 0xfff59e0b, 0xffbbbbbb, 0xffaaaaaa, 0xffef4444, 0xff999999 },
            // 8 Neon (cyberpunk: tuned purple for 5.47:1 contrast)
            { false, 0xff0d0d14, 0xff16161f, 0xffe9eeff, 0xff7d84a0, 0xff20202e,
              0xff00ffcc, 0xffff3d97, 0xffb06bff, 0xffffaa00, 0xff4dd0ff, 0xffb0ff4d, 0xffff6b6b, 0xffc44dff },
            // 9 Vaporwave (cyan / hot pink / purple / mint)
            { false, 0xff15111f, 0xff1f1830, 0xffefe6f6, 0xff938aa8, 0xff2b2240,
              0xff01cdfe, 0xffff71ce, 0xffb967ff, 0xff05ffa1, 0xff8fd0ff, 0xffd0b0ff, 0xffff9fd8, 0xffc79fff },
            // 10 Amber (Tektronix Amber Lab — tuned purple for 5.88:1 contrast)
            { false, 0xff16130e, 0xff211c14, 0xfff2ebdd, 0xff9c9078, 0xff2f271c,
              0xfff59e0b, 0xffef5350, 0xffa882ff, 0xff10b981, 0xffd0c090, 0xffe0d8a0, 0xffe0b090, 0xffd8c0a0 },
            // 11 Arctic (glacier blue / aurora pink / ice cyan / purple)
            { false, 0xff11161b, 0xff192128, 0xffe8f0f5, 0xff8496a0, 0xff242f39,
              0xff38bdf8, 0xfff472b6, 0xffa5f3fc, 0xffc084fc, 0xffb8dcf0, 0xffd8ecdc, 0xffc8dce0, 0xffcdd8ec }
        } };
        return t;
    }

    inline juce::StringArray getThemeNames()
    {
        return { "Ableton Light", "Lab Carbon", "Midnight", "Sakura", "Ocean", "Forest",
                 "Sunset", "Mono", "Neon", "Vaporwave", "Amber", "Arctic" };
    }

    inline void setTheme(int idx) noexcept
    {
        const auto& t = themes()[(size_t)juce::jlimit(0, static_cast<int>(themes().size()) - 1, idx)];
        isLight       = t.light;
        bg            = juce::Colour(t.bg);
        panel         = juce::Colour(t.panel);
        panelElevated = isLight ? juce::Colour(0xffeaecef) : panel.brighter(0.10f);
        scopeBg       = isLight ? juce::Colour(0xffeef0f3) : bg.darker(0.35f);
        text          = juce::Colour(t.text);
        textDim       = juce::Colour(t.textDim);
        knobTrack     = juce::Colour(t.knobTrack);
        mint          = juce::Colour(t.mint);
        pink          = juce::Colour(t.pink);
        lavender      = juce::Colour(t.lavender);
        peach         = juce::Colour(t.peach);
        babyBlue      = juce::Colour(t.babyBlue);
        sage          = juce::Colour(t.sage);
        rose          = juce::Colour(t.rose);
        lilac         = juce::Colour(t.lilac);

        panelLine = text.withAlpha(isLight ? 0.28f : 0.12f);
        grid      = text.withAlpha(isLight ? 0.14f : 0.08f);

        accentTransient = mint;
        accentTonal     = pink;
        accentFull      = lavender;
        accentWarning   = peach;
    }
}

namespace AnatomyDraw
{
    /**
     * 精密音響機器シャーシパネル描画 (ライト/ダーク両対応 + 上端1pxエッジハイライト + 選択アクセント帯)
     */
    inline void drawChassisPanel(juce::Graphics& g, juce::Rectangle<float> bounds,
                                 juce::Colour accent, bool selected, float radius = 6.0f)
    {
        const bool light = AnatomyColors::isLight;
        juce::Colour topC = light
            ? AnatomyColors::panel.brighter(selected ? 0.22f : 0.14f)
            : AnatomyColors::panel.brighter(selected ? 0.06f : 0.03f);
        juce::Colour btmC = light
            ? AnatomyColors::panel.darker(0.05f)
            : AnatomyColors::panel.darker(0.10f);

        juce::ColourGradient surfGrad(topC, bounds.getX(), bounds.getY(),
                                      btmC, bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(surfGrad);
        g.fillRoundedRectangle(bounds, radius);

        // 上端 1px スペキュラハイライト (CNCアルミエッジ感)
        g.setColour(AnatomyColors::rimHighlight(selected ? 0.09f : 0.045f, selected ? 0.72f : 0.50f));
        g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1,
                             bounds.getX() + radius, bounds.getRight() - radius);

        // 選択時のトップ発光レーザーバー
        if (selected)
        {
            g.setColour(accent.withAlpha(light ? 0.20f : 0.28f));
            g.fillRoundedRectangle(bounds.getX() + 1.0f, bounds.getY() + 1.0f,
                                   bounds.getWidth() - 2.0f, 3.0f, 1.5f);
            g.setColour(accent.withAlpha(0.95f));
            g.fillRect(bounds.getX() + radius, bounds.getY() + 0.5f,
                       bounds.getWidth() - radius * 2.0f, 1.5f);
        }

        // 外枠境界線
        g.setColour(selected ? accent.withAlpha(light ? 0.88f : 0.75f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, selected ? 1.25f : 1.0f);
    }

    /**
     * 一段沈み込んだ計器ガラス槽 (ライト/ダーク両対応のリセスド・オシロスコープ枠)
     */
    inline void drawRecessedWell(juce::Graphics& g, juce::Rectangle<float> bounds, float radius = 5.0f)
    {
        g.setColour(AnatomyColors::scopeBg);
        g.fillRoundedRectangle(bounds, radius);

        const bool light = AnatomyColors::isLight;
        juce::ColourGradient topShadow(
            juce::Colours::black.withAlpha(light ? 0.10f : 0.45f), bounds.getX(), bounds.getY(),
            juce::Colours::transparentBlack, bounds.getX(), bounds.getY() + 6.0f, false);
        g.setGradientFill(topShadow);
        g.fillRoundedRectangle(bounds.withHeight(std::min(7.0f, bounds.getHeight())), radius);

        g.setColour(light ? juce::Colours::white.withAlpha(0.55f) : juce::Colours::white.withAlpha(0.05f));
        g.drawHorizontalLine(static_cast<int>(bounds.getBottom()) - 1,
                             bounds.getX() + radius, bounds.getRight() - radius);
    }

    /**
     * 計器スクリーン四隅の照準レティクル (┌ ┐ └ ┘)
     */
    inline void drawCornerReticles(juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, float len = 5.0f)
    {
        g.setColour(col);
        const float x0 = r.getX(), y0 = r.getY(), x1 = r.getRight(), y1 = r.getBottom();
        g.drawLine(x0, y0, x0 + len, y0, 1.0f);
        g.drawLine(x0, y0, x0, y0 + len, 1.0f);
        g.drawLine(x1, y0, x1 - len, y0, 1.0f);
        g.drawLine(x1, y0, x1, y0 + len, 1.0f);
        g.drawLine(x0, y1, x0 + len, y1, 1.0f);
        g.drawLine(x0, y1, x0, y1 - len, 1.0f);
        g.drawLine(x1, y1, x1 - len, y1, 1.0f);
        g.drawLine(x1, y1, x1, y1 - len, 1.0f);
    }

    /**
     * レーン識別バッジ (CH.01 FULLMIX 等)
     */
    inline void drawChannelTag(juce::Graphics& g, int x, int y,
                               const juce::String& chCode, const juce::String& name,
                               juce::Colour accent, bool selected)
    {
        g.setColour(selected ? accent : accent.withAlpha(AnatomyColors::isLight ? 0.78f : 0.55f));
        g.fillRoundedRectangle(static_cast<float>(x), static_cast<float>(y + 4), 2.5f, 12.0f, 1.0f);

        g.setFont(AnatomyColors::monoFont(8.5f, true));
        g.setColour(AnatomyColors::textDim.withAlpha(selected ? 0.98f : 0.78f));
        g.drawText(chCode, x + 6, y, 30, 20, juce::Justification::centredLeft, false);

        g.setFont(AnatomyColors::uiFont(11.0f, true));
        g.setColour(selected ? AnatomyColors::emphasisColour(accent, 0.14f) : accent.withAlpha(0.95f));
        g.drawText(name, x + 36, y, 90, 20, juce::Justification::centredLeft, false);
    }
}
