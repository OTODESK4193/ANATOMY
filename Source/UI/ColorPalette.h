// ==========================================
// File: ColorPalette.h
// ANATOMY Precision Acoustic Lab カラーテーマ & 共通テクニカル描画ヘルパー
// ==========================================
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace AnatomyColors
{
    // 背景・基本色（テーマで書き換わる — デフォルト: Lab Carbon）
    inline juce::Colour bg            { 0xff0d0f13 };
    inline juce::Colour panel         { 0xff151820 };
    inline juce::Colour panelElevated { 0xff1c202a };
    inline juce::Colour scopeBg       { 0xff080a0e };
    inline juce::Colour panelLine     { 0x22e8edf5 };
    inline juce::Colour grid          { 0x15e8edf5 };
    inline juce::Colour text          { 0xffe8edf5 };
    inline juce::Colour textDim       { 0xff7b8499 };
    inline juce::Colour knobTrack     { 0xff222733 };

    // セクション＆タグアクセント（テーマで書き換わる）
    inline juce::Colour mint          { 0xff2ef2d6 }; // Transient: Laser Cyan-Mint
    inline juce::Colour pink          { 0xffff4d8d }; // Tonal:     Laser Magenta-Pink
    inline juce::Colour lavender      { 0xff8c9eff }; // FullMix:   Ice Periwinkle
    inline juce::Colour peach         { 0xffffa73b }; // Layer:     Instrument Amber
    inline juce::Colour babyBlue      { 0xff5ce1ff };
    inline juce::Colour sage          { 0xff9ef0b8 };
    inline juce::Colour rose          { 0xffff5c77 };
    inline juce::Colour lilac         { 0xffc49bff };

    // ANATOMY 固有セクションアクセント
    inline juce::Colour accentFull       { 0xff8c9eff };
    inline juce::Colour accentTransient  { 0xff2ef2d6 };
    inline juce::Colour accentTonal      { 0xffff4d8d };
    inline juce::Colour accentWarning    { 0xffffa73b };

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

    // --- テーマ定義 (全11テーマ: 0 = Lab Carbon + 既存10テーマ) ---
    struct Theme
    {
        juce::uint32 bg, panel, text, textDim, knobTrack;
        juce::uint32 mint, pink, lavender, peach, babyBlue, sage, rose, lilac;
    };

    inline const std::array<Theme, 11>& themes()
    {
        static const std::array<Theme, 11> t = { {
            // 0 Lab Carbon (default: Precision Acoustic Lab — Matte Graphite & Laser Accents)
            { 0xff0d0f13, 0xff151820, 0xffe8edf5, 0xff7b8499, 0xff222733,
              0xff2ef2d6, 0xffff4d8d, 0xff8c9eff, 0xffffa73b, 0xff5ce1ff, 0xff9ef0b8, 0xffff5c77, 0xffc49bff },
            // 1 Midnight (Classic ANATOMY Dark Slate & Pastel)
            { 0xff17141f, 0xff201c2b, 0xffe9e3f2, 0xff8d86a0, 0xff2a2536,
              0xff5eead4, 0xfff472b6, 0xffa78bfa, 0xfffb923c, 0xffaed9f7, 0xffe2f0cb, 0xffffb7b2, 0xffe0c3fc },
            // 2 Sakura (warm pink / magenta / peach / green)
            { 0xff1e1418, 0xff2b1c22, 0xfff3e6ec, 0xffa2888f, 0xff36272e,
              0xff4ade80, 0xfffb7185, 0xffe879f9, 0xfffdba74, 0xfff5b8cf, 0xfff0dccb, 0xffffb0ad, 0xfff0c3e6 },
            // 3 Ocean (teal / cyan / indigo / gold)
            { 0xff0f1720, 0xff17222f, 0xffdce9f2, 0xff7f93a2, 0xff203039,
              0xff2dd4bf, 0xff38bdf8, 0xff818cf8, 0xfffacc15, 0xff8fc9f7, 0xffbfe8e0, 0xff9fd2d8, 0xffaed0f0 },
            // 4 Forest (emerald / lime / cyan / amber)
            { 0xff121a14, 0xff1b2620, 0xffe4f0e6, 0xff85988c, 0xff26332c,
              0xff34d399, 0xffa3e635, 0xff22d3ee, 0xfff59e0b, 0xffaee0c9, 0xffd2f0b8, 0xffb8e0a0, 0xffcde0c3 },
            // 5 Sunset (crimson / orange / violet / yellow)
            { 0xff1f1512, 0xff2b1e18, 0xfff3e9e0, 0xffa08f82, 0xff362a24,
              0xfff43f5e, 0xfffb923c, 0xffc084fc, 0xfffde047, 0xfff7c98f, 0xfff0d9b8, 0xffffb0a0, 0xfff0c3c8 },
            // 6 Mono (Precision Grayscale Instrument)
            { 0xff111214, 0xff1a1c1f, 0xffeceef2, 0xff848994, 0xff272a30,
              0xffffffff, 0xff9ca3af, 0xffd6dae0, 0xfff59e0b, 0xffbbbbbb, 0xffaaaaaa, 0xffef4444, 0xff999999 },
            // 7 Neon (cyberpunk: aqua / hotpink / purple / orange)
            { 0xff0d0d14, 0xff16161f, 0xffe9eeff, 0xff7d84a0, 0xff20202e,
              0xff00ffcc, 0xffff007f, 0xff9933ff, 0xffffaa00, 0xff4dd0ff, 0xffb0ff4d, 0xffff6b6b, 0xffc44dff },
            // 8 Vaporwave (cyan / hot pink / purple / mint)
            { 0xff15111f, 0xff1f1830, 0xffefe6f6, 0xff938aa8, 0xff2b2240,
              0xff01cdfe, 0xffff71ce, 0xffb967ff, 0xff05ffa1, 0xff8fd0ff, 0xffd0b0ff, 0xffff9fd8, 0xffc79fff },
            // 9 Amber (Tektronix Amber Lab)
            { 0xff16130e, 0xff211c14, 0xfff2ebdd, 0xff9c9078, 0xff2f271c,
              0xfff59e0b, 0xffef4444, 0xff8b5cf6, 0xff10b981, 0xffd0c090, 0xffe0d8a0, 0xffe0b090, 0xffd8c0a0 },
            // 10 Arctic (glacier blue / aurora pink / ice cyan / purple)
            { 0xff11161b, 0xff192128, 0xffe8f0f5, 0xff8496a0, 0xff242f39,
              0xff38bdf8, 0xfff472b6, 0xffa5f3fc, 0xffc084fc, 0xffb8dcf0, 0xffd8ecdc, 0xffc8dce0, 0xffcdd8ec }
        } };
        return t;
    }

    inline juce::StringArray getThemeNames()
    {
        return { "Lab Carbon", "Midnight", "Sakura", "Ocean", "Forest", "Sunset",
                 "Mono", "Neon", "Vaporwave", "Amber", "Arctic" };
    }

    inline void setTheme(int idx) noexcept
    {
        const auto& t = themes()[(size_t)juce::jlimit(0, static_cast<int>(themes().size()) - 1, idx)];
        bg            = juce::Colour(t.bg);
        panel         = juce::Colour(t.panel);
        panelElevated = panel.brighter(0.10f);
        scopeBg       = bg.darker(0.35f);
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

        panelLine = text.withAlpha(0.12f);
        grid      = text.withAlpha(0.08f);

        accentTransient = mint;
        accentTonal     = pink;
        accentFull      = lavender;
        accentWarning   = peach;
    }
}

namespace AnatomyDraw
{
    /**
     * 精密音響機器シャーシパネル描画 (微細マットグラデ + 上端1pxアルミハイライト + 選択アクセント帯)
     */
    inline void drawChassisPanel(juce::Graphics& g, juce::Rectangle<float> bounds,
                                 juce::Colour accent, bool selected, float radius = 6.0f)
    {
        // マットサーフェス微細グラデーション
        juce::ColourGradient surfGrad(
            AnatomyColors::panel.brighter(selected ? 0.06f : 0.03f), bounds.getX(), bounds.getY(),
            AnatomyColors::panel.darker(0.10f), bounds.getX(), bounds.getBottom(), false);
        g.setGradientFill(surfGrad);
        g.fillRoundedRectangle(bounds, radius);

        // 上端 1px スペキュラハイライト (CNCアルミエッジ感)
        g.setColour(juce::Colours::white.withAlpha(selected ? 0.09f : 0.045f));
        g.drawHorizontalLine(static_cast<int>(bounds.getY()) + 1,
                             bounds.getX() + radius, bounds.getRight() - radius);

        // 選択時のトップ発光レーザーバー
        if (selected)
        {
            g.setColour(accent.withAlpha(0.28f));
            g.fillRoundedRectangle(bounds.getX() + 1.0f, bounds.getY() + 1.0f,
                                   bounds.getWidth() - 2.0f, 3.0f, 1.5f);
            g.setColour(accent.withAlpha(0.95f));
            g.fillRect(bounds.getX() + radius, bounds.getY() + 0.5f,
                       bounds.getWidth() - radius * 2.0f, 1.5f);
        }

        // 外枠境界線
        g.setColour(selected ? accent.withAlpha(0.75f) : AnatomyColors::panelLine);
        g.drawRoundedRectangle(bounds.reduced(0.5f), radius, selected ? 1.25f : 1.0f);
    }

    /**
     * 一段沈み込んだ計器ガラス槽 (リセスド・オシロスコープ / ディスプレイ枠)
     */
    inline void drawRecessedWell(juce::Graphics& g, juce::Rectangle<float> bounds, float radius = 5.0f)
    {
        g.setColour(AnatomyColors::scopeBg);
        g.fillRoundedRectangle(bounds, radius);

        // 上端インナーシャドウ
        juce::ColourGradient topShadow(juce::Colours::black.withAlpha(0.45f), bounds.getX(), bounds.getY(),
                                       juce::Colours::transparentBlack, bounds.getX(), bounds.getY() + 7.0f, false);
        g.setGradientFill(topShadow);
        g.fillRoundedRectangle(bounds.withHeight(std::min(8.0f, bounds.getHeight())), radius);

        // 下端微細リムハイライト
        g.setColour(juce::Colours::white.withAlpha(0.05f));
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
        // 小さな発光バー
        g.setColour(selected ? accent : accent.withAlpha(0.55f));
        g.fillRoundedRectangle(static_cast<float>(x), static_cast<float>(y + 4), 2.5f, 12.0f, 1.0f);

        // CH コード (等幅)
        g.setFont(AnatomyColors::monoFont(8.5f, true));
        g.setColour(AnatomyColors::textDim.withAlpha(selected ? 0.95f : 0.72f));
        g.drawText(chCode, x + 6, y, 30, 20, juce::Justification::centredLeft, false);

        // レーン名
        g.setFont(AnatomyColors::uiFont(11.0f, true));
        g.setColour(selected ? accent.brighter(0.15f) : accent.withAlpha(0.92f));
        g.drawText(name, x + 36, y, 90, 20, juce::Justification::centredLeft, false);
    }
}
