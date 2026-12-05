#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <atomic>
#include "HpssSeparator.h"

/**
 * Hybrid4DSeparator
 *
 * ANATOMY V1.3 オリジナル・オフライン純粋2成分 4軸ハイブリッド分離エンジン。
 *
 *   Stage 0: 全体事前スキャンによる連続プロファイリング (One-Shot / Polyphonic / Pitch-Sweep)
 *   Stage 1: ゼロ位相 (fftshift 済み) 3スケール WOLA-STFT (N_L=4096, N_M=1024, N_S=256)
 *   Stage 2: 4軸物理特徴量マトリクス
 *            (1) 2D 構造テンソル (異方性 + 傾斜角 + 低域ピッチスイープ救済)
 *            (2) 非因果マルチバンド音量微分 ΔL + ERB 16バンド広帯域同期性 W_sync
 *            (3) 複素位相加速度 (2階/3階差分) + 周波数方向群遅延集中度 (SNR 信頼度ゲート付)
 *            (4) 局所スペクトル尖度 (Tonality) + 倍音コーム一致度
 *   Stage 3: 周波数帯域重み付け統合 + 非周期ノイズ動的帰属 (NOISE ノブ連動)
 *            + ステレオコヒーレンス適応マスク γ_LR + Wiener ソフトマスク & 2D 平滑化
 *   Stage 4: 3スケール反復カスケード減算 (Pass 1 長窓 → Pass 2 中窓 → Pass 3 短窓 → Pass 4 相互再精錬)
 *   Stage 5: TKEO + 広帯域オンセット融合プリリンギング消去ゲート &
 *            最終減算 tonal = input - trans による機械精度完全再構成 (Null テスト通過)
 */
class Hybrid4DSeparator
{
public:
    Hybrid4DSeparator() = default;

    void separate(const juce::AudioBuffer<float>& input,
                  double sampleRate,
                  const SeparationParams& params,
                  juce::AudioBuffer<float>& outTrans,
                  juce::AudioBuffer<float>& outTonal,
                  SeparationProfile& outProfile,
                  std::atomic<float>& progressAtom,
                  juce::Thread* callingThread);
};
