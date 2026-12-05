#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdint>
#include <array>

/**
 * SampleTagBits
 * マルチラベル対応の 7 カテゴリビットマスク。
 */
namespace SampleTag
{
    enum Bit : uint32_t
    {
        None      = 0u,
        Transient = 1u << 0, // アタック・クリック・リム・トップ
        Tonal     = 1u << 1, // シンセ・コード・パッド・メロディ・音程持続音
        Bass      = 1u << 2, // 808・サブベース・低域キック胴鳴り
        Perc      = 1u << 3, // スネア・タム・ハイハット・打楽器単発
        Loop      = 1u << 4, // ドラムループ・リズムループ・複数ヒット長尺
        FX        = 1u << 5, // ライザー・スイープ・インパクト・SFX
        Texture   = 1u << 6  // フォーリー・ノイズ・アンビエンス・エア感
    };

    static constexpr int kNumTags = 7;

    inline constexpr std::array<uint32_t, kNumTags> kAllBits = {
        Transient, Tonal, Bass, Perc, Loop, FX, Texture
    };

    inline const char* getName(uint32_t bit) noexcept
    {
        switch (bit)
        {
            case Transient: return "TRANSIENT";
            case Tonal:     return "TONAL";
            case Bass:      return "BASS";
            case Perc:      return "PERC";
            case Loop:      return "LOOP";
            case FX:        return "FX";
            case Texture:   return "TEXTURE";
            default:        return "ALL";
        }
    }

    inline const char* getShortBadge(uint32_t bit) noexcept
    {
        switch (bit)
        {
            case Transient: return "TRN";
            case Tonal:     return "TNL";
            case Bass:      return "BAS";
            case Perc:      return "PRC";
            case Loop:      return "LOP";
            case FX:        return "FX";
            case Texture:   return "TEX";
            default:        return "";
        }
    }

    // レーン別の標準推奨タグ (laneIndex: 1=Transient, 2=Tonal, 3=Layer)
    inline uint32_t getDefaultLaneFilter(int laneIndex) noexcept
    {
        if (laneIndex == 1) return Transient;
        if (laneIndex == 2) return Tonal | Bass;
        return None; // Layer は全タグ対象 (ブラウザ側では ALL)
    }
}

/**
 * SampleMetadata
 * メモリ上および永続キャッシュに保持する 1 サンプルあたりの軽量メタデータ (~120 bytes)
 */
struct SampleMetadata
{
    juce::String fullPath;
    juce::String fileName;
    juce::String folderName;
    int folderIndex = -1;

    juce::int64 fileSize = 0;
    juce::int64 modTimeMs = 0;

    uint32_t tagMask = SampleTag::None;
    float durationSec = 0.0f;
    float brightness = 0.5f;     // 0.0 (Low/Dark) .. 1.0 (High/Bright)
    float lowRatio = 0.0f;       // < 200Hz エネルギー比率
    float harmonicity = 0.0f;    // 0..1 音程明瞭度
    bool analyzed = false;
    bool userLocked = false;     // 手動タグ修正保護フラグ
};

/**
 * SampleTagAnalyzer
 * 1 ファイルあたり 2〜5ms で音響特徴量（長さ・アタック・クレスト・オンセット密度・
 * 3帯域比・スペクトル重心・平坦度・周期性・エンベロープ形状）と
 * パス/ファイル名ヒントを融合し、マルチラベル 7 タグを自動分類する。
 */
class SampleTagAnalyzer
{
public:
    static bool analyzeFile(const juce::File& file,
                            juce::AudioFormatManager& formatManager,
                            SampleMetadata& outMeta);

    static void analyzeBuffer(const juce::AudioBuffer<float>& monoOrStereo,
                              double sampleRate,
                              double fullDurationSec,
                              const juce::String& filePathHint,
                              SampleMetadata& outMeta);
};
