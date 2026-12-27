# ANATOMY ユーザーマニュアル

**バージョン 2.0.0** ｜ 対象 DAW: Ableton Live 11 / 12 ｜ フォーマット: VST3 / Standalone (Windows 64-bit)

<p align="center">
  <img src="Screenshot_V2.jpg" alt="ANATOMY V2.0.0 — HYBRID 4D & Limiter (Ableton Light)" width="800">
</p>
<p align="center">
  <img src="Screenshot_Sampler.jpg" alt="ANATOMY V2.0.0 — SAMPLER P&L Loop & AP_Filter" width="395">
  &nbsp;
  <img src="Screenshot_Mix.jpg" alt="ANATOMY V2.0.0 — MIX, Auto-Duck & OTTx2" width="395">
</p>

---

## 目次

1. [ANATOMY とは](#1-anatomy-とは)
2. [システム要件とインストール](#2-システム要件とインストール)
3. [インターフェース概要](#3-インターフェース概要)
4. [クイックスタート](#4-クイックスタート)
5. [エンジンモード詳細（TIME / HYBRID / SAMPLER）](#5-エンジンモード詳細time--hybrid--sampler)
6. [各レーンコントロール詳細（MAIN / MIX / Auto-Duck）](#6-各レーンコントロール詳細main--mix--auto-duck)
7. [波形ディスプレイ・拡大・マーカー・ループ操作](#7-波形ディスプレイ拡大マーカーループ操作)
8. [スマートサンプルブラウザ & プリセットブラウザ / A・B 比較](#8-スマートサンプルブラウザ--プリセットブラウザ--a・b-比較)
9. [エフェクト操作方法とリファレンス（全 8 種）](#9-エフェクト操作方法とリファレンス全-8-種)
10. [ステムエクスポート & DAW ドラッグ出力](#10-ステムエクスポート--daw-ドラッグ出力)
11. [テーマ・リサイズ & DAW プロジェクト保存・復元](#11-テーマリサイズ--daw-プロジェクト保存・復元)
12. [テクニックと実践ワークフロー](#12-テクニックと実践ワークフロー)
13. [トラブルシューティング](#13-トラブルシューティング)
14. [技術仕様](#14-技術仕様)

---

## 1. ANATOMY とは

**ANATOMY** は、手持ちのオーディオサンプルを **Transient（過渡成分）** / **Tonal（持続・調波成分）** / **Layer（自由差し替え）** に分解・合成し、各レーン独立のミキシング・Auto-Duck・6 スロット FX バスで加工できるサウンドデザイン専用ラボ兼サンプラープラグインです。

### 4 つの信号レーン

| レーン | 内容 | 主な用途 |
|---|---|---|
| **CH.01 FULLMIX** | 全レーン統合後の最終出力（エネルギー比率カラー表示） | 全体確認・`MUTATE`・`BEFORE`/`AFTER`・最終リミッティング |
| **CH.02 LAYER** | 外部サンプルを自由に追加する独立レイヤー | サブ・アタック・テクスチャ補強、`MATCH` キー合わせ |
| **CH.03 TRANSIENT** | 過渡アタック／クリック成分 | パンチ・スナップの強調、Auto-Duck のトリガー源 |
| **CH.04 TONAL** | 持続ボディ／調波成分 | 音程・余韻シェイピング、`SAMPLER` キー解析の優先参照先 |

---

## 2. システム要件とインストール

| 項目 | 要件 |
|---|---|
| **OS** | Windows 10 / 11（64-bit） |
| **フォーマット** | VST3 / Standalone |
| **CPU** | AVX2 対応必須（Intel Haswell 2013 年以降 / AMD Ryzen 2017 年以降） |
| **RAM** | 256 MB 以上 |
| **ディスク** | 50 MB 以上 |
| **推奨 DAW** | Ableton Live 11 / 12 |

### インストール

1. [Releases ページ](https://github.com/OTODESK4193/ANATOMY/releases/latest) から最新の `ANATOMY.vst3` をダウンロード
2. `C:\Program Files\Common Files\VST3\` へコピー
3. DAW のプラグイン設定から再スキャンを実行

---

## 3. インターフェース概要

```
┌─────────────────────────────────────────────────────────────────────────┐
│ ANATOMY V2.0.0  [◀|PRESET|▶|SAVE|A|B]  [OLED] [METER] [INIT][LOAD][◀][▶][RST][100%][Theme] │
├─────────────────────────────────────────────────────────────────────────┤
│ SPLICE/SAMPLER ENGINE: [TIME|HYBRID|SAMPLER]  |  分離軸 or ENV/P&L+波形  │
├───────────────────────────────────┬─────────────────────────────────────┤
│ CH.01 FULLMIX [MUTATE][EXP][BFR]  │ CH.02 LAYER  [BROWSE..][L|M|S][SNP] │
│ (Loop時 LS/LE/XF ドラッグ可)       │ [REV|Ø] | [MATCH]  [MAIN|MIX] 3ノブ  │
├───────────────────────────────────┼─────────────────────────────────────┤
│ CH.03 TRANSIENT [BROWSE..][L|M|S] │ CH.04 TONAL  [BROWSE..][L|M|S][SNP] │
│ [PITCH/RSMP] [GAIN] [REV|Ø] [M/M] │ [OFFSET][REL][PITCH/STRC][GAIN][M/M]│
├───────────────────────────────────┴─────────────────────────────────────┤
│ [TRANSIENT FX | TONAL FX | LAYER FX | FULL MIX FX]  S01->S06 (D&D並替)  │
│ [インスペクタ: 選択中スロットの詳細パラメータ + 動的ビジュアライザー]      │
└─────────────────────────────────────────────────────────────────────────┘
```

- **ヘッダー**: プリセット操作 `[◀ | PRESET | ▶ | SAVE]`、`A / B` 完全音声比較、OLED ステータス（`SR` / `LEN` / ファイル名）、L/R LED メーター、`INIT`（全クリア）、`LOAD`（音源読込）、`◀ / ▶`（前後ファイル）、`RST`（パラメータ初期化）、`100%`（拡大プリセット切替）、テーマ切替（12 種）。
- **デフォルト FX**: 起動時の `FULL MIX FX` 最終段 **`S06`** には **`Limiter`（`Limit` / `Mix 100%` / `Ceiling -1.0 dB` / `In Gain 0.0 dB`）** が配置され、ピーク超過を防ぎます。

---

## 4. クイックスタート

1. **音源を読み込む**: ウィンドウへ WAV / AIFF / FLAC / MP3 をドラッグ＆ドロップ（または `LOAD` / `BROWSE`）。
2. **分離を確認する**: 各レーンの **`S`（Solo）** / **`M`（Mute）** で成分を試聴し、`TIME` / `HYBRID` を切り替える。
3. **音作りする**: `MAIN` タブでピッチやオフセット、`MIX` タブで `PAN` / `WID` / `HPF` / `LPF` / `DUCK`、下段 FX ラックで 6 スロットまで自由にエフェクトを挿す。
4. **アイデア出し**: **`MUTATE`** を押して未ロック（`L` OFF）レーンを一括ランダム差し替え。戻したいときは右クリック → `Undo Last Mutate`。
5. **演奏または書出し**: `SAMPLER` モードで MIDI 演奏するか、`EXP` / `EXPORT` で 32-bit float WAV を DAW へドラッグ。

---

## 5. エンジンモード詳細（TIME / HYBRID / SAMPLER）

左上の 3 セグメントスイッチで切り替えます。

### 5.1 `TIME`（時間領域 cos² クロスフェード）

- `CLICK HOLD (0.0–50.0 ms, 既定 10.0)`: Transient 保持区間
- `SUSTAIN FADE-IN (1.0–100.0 ms, 既定 5.0)`: cos² クロスフェード時間
- 常に `Transient(t) + Tonal(t) == Original(t)`（Null 誤差 `0.0000`）の完全再構成を保証します。

### 5.2 `HYBRID`（4D マルチスケール・スペクトル分離）

| パラメーター | 範囲 | 既定 | 説明 |
|---|---|---|---|
| **SPLIT (%)** | `-100 – +100` | `0` | Tonal ↔ Transient の分離バランス |
| **FOCUS (%)** | `0 – 100` | `55` | スペクトルマスクの鋭さ |
| **NOISE (%)** | `-100 – +100` | `0` | 定常ノイズ成分の振り分け（Tonal / Auto / Transient） |
| **TIGHT (%)** | `0 – 100` | `50` | プリリング抑制・ゲート引き締め |

左下に解析プロファイル 3 連ゲージ（**`1SH`** ワンショット / **`PLY`** ポリフォニック / **`SWP`** ピッチスイープ）をリアルタイム表示します。

### 5.3 `SAMPLER`（クロマチック演奏エンジン）

ヘッダー右に現在の分離ソース（**`SRC: TIME`** / **`SRC: HYBRID`**）を小さく表示します。

- **切替ボタン**: **`REPITCH`** / **`STRETCH`**（Signalsmith Stretch）、**`MONO`** / **`POLY 12`**（最大 12 音）
- **`ENV` サブタブ**:
  - **`ROOT`（`C1–C7`, 既定 `C4`）** ＋ **`AUTO` ワンショットボタン**:
    - クリックすると `customTonalBuffer`（個別差し替え Tonal）→ `rawInputBuffer` → `tonalBufferUI` の順でピッチ解析（ファイル名キー / 高精度 YIN）を実行します。
    - 待機時はニュートラル外観（トグルではありません）。ソース未ロード時はグレーアウト。
    - 実行直後 1.8 秒間、成功時は **`C#3`** 等をアクセント表示、検出不能時は **`N/A`** を表示しつつ **`C4`** にリセットします。
  - **`ATK` (`0–2000 ms`, `2.0`) / `DEC` (`1–5000 ms`, `250`) / `SUS` (`0–100%`, `100%`) / `REL` (`1–5000 ms`, `180`) / `CRV` (`-1..+1`, `0`)**: レイズドコサイン立ち上がり＋カーブ調整付きのアンチクリック ADSR。右側にライブ `ENV CURVE` を描画。
- **`P&L` サブタブ**:
  - **`P.AMT` (`-48..+48 st`, `0.0`) / `P.DEC` (`1–1000 ms`, `40.0`)**: 指数減衰ピッチエンベロープ（`τ = dec / 3.5`）。
  - **`LOOP` (`ON/OFF`, `OFF`) / `L.STR` (`0–99.8%`, `20%`) / `L.END` (`0.2–100%`, `70%`) / `XFADE` (`0–45%`, `5%`)**:
    - 初回は Start → End を通し、以降は `[L.STR .. L.END]` を等電力 `cos/sin` クロスフェードでループします（最小ループ幅 **32 サンプル** ≒ 0.7 ms）。
    - 右側にライブ `PITCH & LOOP` プレビューを表示。

---

## 6. 各レーンコントロール詳細（MAIN / MIX / Auto-Duck）

### 6.1 共通ヘッダーのピルボタン

- **`L`（Lock）**: `MUTATE` 実行時にそのレーンを差し替え対象から保護します。
- **`M`（Mute）**: レーンをミュート（`S` が有効な場合は Solo が優先）。
- **`S`（Solo）**: 選択レーンのみ試聴。
- **`SNAP`**: ゼロクロス吸着 ON/OFF。
- **`BROWSE` / `DIR` / `RND` / `◀` / `▶` / `RST` / `EXP`**: ブラウザ起動、フォルダ管理、ランダム（右クリックで 1 つ前に戻る）、前後移動、個別クリア、D&D WAV 書き出し。

### 6.2 `MAIN` サブタブ

- **CH.03 TRANSIENT**: `PITCH (-12..+12 st)`、`RSMP/STRC` 切替（既定 `Resample`）、`GAIN (-60..+6 dB)`、`REV` / `Ø`
- **CH.04 TONAL**: `OFFSET (-500..+500 ms)`、`RELEASE (10–5000 ms, 既定 500)`、`PITCH`、`RSMP/STRC`（既定 `Stretch`）、`GAIN`
- **CH.02 LAYER**: `OFFSET (0–500 ms)`、`PITCH`、`RSMP/STRC`（既定 `Stretch`）、`GAIN`、`REV` / `Ø` | **`MATCH`**（ワンショットキー合わせ）
  - **`MATCH`** はトグルではなくワンショット実行ボタンです。`REV`/`Ø` との間に区切り線があり、Layer または参照先（`customTonal` → `tonal` → `raw`）が未ロードのときはグレーアウトします。
  - 実行直後 1.8 秒間、成功時は **`+2.0st`** 等の最短半音シフト（`-12..+12 st`）を表示し、検出不能時は **`N/A`** を表示しつつ `layerPitch` を **`±0.0 st`** にリセットします。

### 6.3 `MIX` サブタブ（非アクティブ側に変更があると LED ドット点灯）

| コントロール | 範囲 | 既定 | 説明 |
|---|---|---|---|
| **PAN** | `L100 – C – R100` | `C` | 0 dB センターユニティ Balance Pan |
| **WID** | `0 – 200%` | `100%` | M/S ステレオ幅（`0%` モノ化 / `200%` ワイド） |
| **HPF** | `20 – 2000 Hz` | `OFF` | 12 dB/oct TPT-SVF ハイパス（下端で完全バイパス） |
| **LPF** | `200 – 20000 Hz` | `OFF` | 12 dB/oct TPT-SVF ローパス（上端で完全バイパス） |
| **DUCK** *(Tonal/Layer)* | `0 – 100%` | `OFF` | Transient 過渡アタックに連動する Auto-Duck 量 |
| **D.REL** *(Tonal/Layer)* | `10 – 300 ms` | `80 ms` | 個別リカバリー時間（95% 回復時間が `D.REL` に一致） |
| **REV / Ø** | `ON / OFF` | `OFF` | バッファ反転 / 180° 位相反転 |

---

## 7. 波形ディスプレイ・拡大・マーカー・ループ操作

- **ネイティブ時間軸表示**: `CH.02/03/04` はシフトなしのネイティブ時間軸で描画されるため、Start/End マーカーがズレません。`Auto-Duck` の適用結果はアライメント済みの `CH.01 FULLMIX` に反映されます。
- **クリック拡大画面（`ExpandedWaveformOverlay`）**: 波形エリアをクリックすると拡大ビューが開きます（`+`/`-`/`FIT`/`1:1`/`SNAP`/`EXPORT`/`CLOSE`、ホイールズーム、`Esc` で閉じる）。
- **Start / End & 相対フェード**: 黄色（Start）・赤色（End）マーカーをドラッグすると、FADE も相対的に追従します（`Shift` で `SNAP` 一時解除）。
- **Sampler Loop 直接操作（`CH.01 FULLMIX`・拡大画面）**:
  - `SAMPLER` モードかつ `LOOP ON` 時、DSP と完全一致した基準長（`canonicalLoopRefSamples`）上に **`LS`**（Start）・**`LE`**（End）・**`XF`**（クロスフェード丸ハンドル）を描画します。
  - `LS`/`LE`/`XF` をマウスで直接掴んでドラッグ可能。`[LS .. LS + xfW]` のゴースト帯、`[LE - xfW .. LE]` の `cos` 実線 / `sin` 破線カーブ、`XF XXms` バッジ、ドラッグ中の上部 HUD 数値表示を備えます。
- **`MUTATE`（CH.01 FULLMIX）**:
  - クリックで未ロックレーンをライブラリからランダム差し替え。
  - 右クリックメニュー: `Undo Last Mutate`、`Include Pitch (±4 st)`（**既定 OFF**）、`Include Offset`（既定 ON）、`Include Filter`（既定 OFF）、`Include Pan / Width`（既定 OFF）。

---

## 8. スマートサンプルブラウザ & プリセットブラウザ / A・B 比較

### 8.1 スマートサンプルブラウザ（`BROWSE`）

- 複数フォルダ共有管理、テキスト検索、**7 タグ自動音響分類**（`TRANSIENT` / `TONAL` / `BASS` / `PERC` / `LOOP` / `FX` / `TEXTURE`）、`KEEP`、試聴プレイヤー（**既定音量 40%**）、AppleDouble（`._*`）等の不要システムファイル自動除外。

### 8.2 プリセットブラウザ（`PRESET` / `SAVE`）

- 保存先: `%APPDATA%\OTODESK\ANATOMY\Presets\*.anat`
- 2 種類の保存形式を選択可能:
  - **`REF`（軽量参照・既定）**: パス参照のみで省容量
  - **`EMB`（音声同梱ポータブル）**: 音源バッファごと同梱し別環境へ持ち運び可能
- 検索、`ALL`/`REF`/`EMB` フィルタ、ソート、`EXPORT`/`IMPORT`/`DELETE`/`FOLDER`、右クリックメニュー対応。

### 8.3 A / B スナップショット比較

- ヘッダーの **`A` / `B`** は、パラメータだけでなく **全 6 音声バッファ・サンプルレート・ロック状態・FX 配置** を丸ごと保持し、非破壊で瞬時に比較できます（初回 `B` 切替時は `A` を自動複製）。

---

## 9. エフェクト操作方法とリファレンス（全 8 種）

各レーンに **6 スロット（`S01 -> S06`）** を搭載。カード上部をドラッグして処理順序をリアルタイム変更でき、選択スロットの詳細・動的ビジュアライザーが最下部インスペクタに表示されます。

| エフェクト | 主なパラメーター（範囲 / 既定） |
|---|---|
| **Saturation** | 10 モード（`Soft Tanh`〜`Cubic`）、`Drive` `1–16` (`2.0`)、`Trim` `-12..+12 dB` (`0`)、`Pre HPF` `20–2000 Hz` (`20`)、`Dry/Wet` `0–1` (`0`) |
| **BitCrusher** | `Bits` `2–24` (`8`)、`Downsample` `1–32x` (`4`)、`Jitter` `0–1` (`0`)、`Dry/Wet` `0–1` (`0`) |
| **Noise Generator** | `WHITE`/`PINK`/`BROWN`/`BLUE`、`Decay` `1–1000 ms` (`100`)、`Attack` `0–50 ms` (`0`)、`Gain` `-60..0 dB` (`0`)、`BP Freq` `0–4000 Hz` (`0`)、`Dry/Wet` `0–1` (`0`) |
| **OTT (OTT×2)** | Stage 1/2 カスケード（`OTT2 ON`）、`Depth` `0–1` (`0`)、`Time` `0.1–10` (`1.35`)、X-Over `L/M 40–1000` (`140`) / `M/H 1000–15000` (`3800`)、`Gate` `-70..-20 dBFS` (`-45`)、`Phase` `Color/Align` (`Align`)、各帯域 `Up/Down/Gain`、動的帯域メーター |
| **Glue Compressor** | `Thr` `-40..0 dBFS` (`-18`)、`Ratio` `1–20` (`2`)、`Atk` `1–100 ms` (`30`)、`Rel` `10–1000 ms` (`200`)、`Makeup` `-12..+12 dB` (`0`)、`Mix` `0–1` (`0`)、動的 GR メーター |
| **Limiter** | `Mode` `Limit/Clip` (`Limit`)、`In Gain` `0–24 dB` (`0`)、`Ceiling` `-24..0 dB` (FullMix: `-1.0`, 他: `-0.1`)、`Mix` `0–1` (FullMix S06: `1.0`, 他: `0.0`)、動的 GR メーター |
| **Transient Shaper** | `Attack` `-1..+1` (`0`)、`Sustain` `-1..+1` (`0`)、`Mix` `0–1` (`0`) |
| **AP_Filter** | `Mode` `×1/×2/×4`（最大 **128 段** Cytomic TPT-SVF オールパス）、`Freq` `20–20000 Hz` (`200`)、`Amount` `0–32` (`8`)、`Pinch (Q)` `0.5–10.0` (`0.707`)、`Out Gain` `-12..+12 dB` (`0`)、`Safety Clip` (`ON`)、`Mix` `0–1` (`1.0`, 既定スロット未使用)、ライブ群遅延ビューア |

---

## 10. ステムエクスポート & DAW ドラッグ出力

- **各レーンの `EXP` ボタン（`CH.01` は `EXPORT`）**: オフラインレンダリングされた 32-bit float WAV を、そのまま DAW タイムラインやサンプラーへドラッグ＆ドロップできます（全レーンの `MIX` / `Auto-Duck` / `FX` / `OFFSET` が反映済み）。

---

## 11. テーマ・リサイズ & DAW プロジェクト保存・復元

- **12 テーマ**: `Ableton Light`（既定）、`Lab Carbon`、`Midnight`、`Sakura`、`Ocean`、`Forest`、`Sunset`、`Mono`、`Neon`、`Vaporwave`、`Amber`、`Arctic`。
- **リサイズ**: 最小 `1000×740` 〜 最大 `1680×1240`（ヘッダーボタンで `100%` / `120%` / `135%` 切替）。
- **プロジェクト保存/復元**: 全音声バッファ・カスタム差し替え・パラメータ・トリム/フェード・FX 配置・ロック状態・分離モードを自動保存/復元（旧バージョンのセッションとの後方互換を維持）。

---

## 12. テクニックと実践ワークフロー

1. **ベースとキックの分離・共存**: `CH.04 TONAL` / `CH.02 LAYER` の `MIX` タブで `DUCK` を `50–80%`、`D.REL` を `40–100 ms` に設定すると、トランジェントのアタック瞬間だけ自然に沈みます。
2. **異種サンプルのキー統合**: `CH.02 LAYER` に素材を載せ `MATCH` を押すと、最短半音シフトで自動的にキーが揃います（判定不能な非音程音は `N/A` → `±0.0 st`）。
3. **極小マイクロループ合成**: `SAMPLER` モードで `LOOP ON` にし、`CH.01 FULLMIX` 拡大画面で `LS` と `LE` を近づけて（最小 32 サンプル）`XF` ハンドルで滑らかにすると、打楽器からシンセ音色を作れます。
4. **AP_Filter による位相分散**: `TRANSIENT` や `FULLMIX` に `AP_Filter`（`×2`/`×4`, `Pinch 2–10`）を挿すと、レーザー的なレーザーキックや厚みのあるスネアが作れます。

---

## 13. トラブルシューティング

- **`AUTO` / `MATCH` が `N/A` になる**: クラップやノイズ成分の多い非音程サンプルは YIN で判定できません。キー表記付きファイル名（例: `Bass_C#2.wav`, `Pad_Am.wav`）を使うか、音程感のあるサンプルでお試しください。`N/A` 時は自動で安全な基準値（`C4` / `±0.0 st`）に戻ります。
- **`MUTATE` で `Pitch` が動かない**: V2.0.0 では `MUTATE` の `Include Pitch (±4 st)` は既定で **OFF** です。必要な場合は `MUTATE` 右クリックメニューから ON にしてください。
- **プラグインが表示されない**: `C:\Program Files\Common Files\VST3\ANATOMY.vst3` の配置と DAW 再スキャン、64-bit / AVX2 環境をご確認ください。
- **音が出ない / 片側だけ鳴る**: 各レーンの `M` / `S`、`PAN`、`HPF`/`LPF`、`BEFORE` 状態をご確認ください。

---

## 14. 技術仕様

| 項目 | 仕様 |
|---|---|
| サンプル精度 / チャンネル | 32-bit float / ステレオ出力 |
| 対応サンプルレート | 44.1 / 48 / 88.2 / 96 kHz（最大 192 kHz 耐性検証済み） |
| レイテンシー | `0 samples`（Signalsmith Stretch ゼロレイテンシー高速プリセット採用） |
| パラメーター数 | 318（`pluginval` Strictness 10 検証済み） |
| 自動テスト | `Hybrid4DTest` Tests 1–12 全パス |
| リアルタイム安全性 | `processBlock` 内メモリアロケーション / ロック排除、SPSC・atomic 通信、`ScopedNoDenormals`、SR 不一致フェイルセーフ |

---

*ANATOMY ユーザーマニュアル v2.0.0 ｜ Developer: @OTODESK ｜ Framework: JUCE 9.0.x ｜ Target: Ableton Live 11 / 12*
