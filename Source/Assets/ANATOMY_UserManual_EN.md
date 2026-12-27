# ANATOMY User Manual

**Version 2.0.0** | Target DAW: Ableton Live 11 / 12 | Format: VST3 / Standalone (Windows 64-bit)

<p align="center">
  <img src="Screenshot_V2.jpg" alt="ANATOMY V2.0.0 — HYBRID 4D & Limiter (Ableton Light)" width="800">
</p>
<p align="center">
  <img src="Screenshot_Sampler.jpg" alt="ANATOMY V2.0.0 — SAMPLER P&L Loop & AP_Filter" width="395">
  &nbsp;
  <img src="Screenshot_Mix.jpg" alt="ANATOMY V2.0.0 — MIX, Auto-Duck & OTTx2" width="395">
</p>

---

## Table of Contents

1. [About ANATOMY](#1-about-anatomy)
2. [System Requirements & Installation](#2-system-requirements--installation)
3. [Interface Overview](#3-interface-overview)
4. [Quick Start Guide](#4-quick-start-guide)
5. [Engine Modes (TIME / HYBRID / SAMPLER)](#5-engine-modes-time--hybrid--sampler)
6. [Lane Controls (MAIN / MIX / Auto-Duck)](#6-lane-controls-main--mix--auto-duck)
7. [Waveform Displays, Zoom, Markers & Loop Handles](#7-waveform-displays-zoom-markers--loop-handles)
8. [Smart Sample Browser, Preset Browser & A/B Snapshots](#8-smart-sample-browser-preset-browser--ab-snapshots)
9. [Working with Effects & Reference (8 DSP Modules)](#9-working-with-effects--reference-8-dsp-modules)
10. [Stem Export & DAW Drag Output](#10-stem-export--daw-drag-output)
11. [Themes, Resize & DAW Project Save / Restore](#11-themes-resize--daw-project-save--restore)
12. [Workflows & Creative Tips](#12-workflows--creative-tips)
13. [Troubleshooting](#13-troubleshooting)
14. [Technical Specifications](#14-technical-specifications)

---

## 1. About ANATOMY

**ANATOMY** is a high-performance open-source sound design lab and playable sampler plugin (VST3 / Standalone). It separates audio into **Transient** and **Tonal** components (via **cos² Time-Domain** or **4D Hybrid Spectral** separation), pairs them with an independent **Layer** lane, and routes each signal through per-lane mixing, dual-envelope **Auto-Duck**, and 6-slot modular FX chains.

### The Four Signal Lanes

| Lane | Content | Primary Use |
|---|---|---|
| **CH.01 FULLMIX** | Recombined output (energy-ratio color display) | Overall monitoring, `MUTATE`, `BEFORE`/`AFTER`, final limiting |
| **CH.02 LAYER** | Custom independent sample lane | Sub/attack/texture reinforcement & `MATCH` key alignment |
| **CH.03 TRANSIENT** | Attack / click component | Punch & snap sculpting; Auto-Duck sidechain trigger |
| **CH.04 TONAL** | Sustained / harmonic component | Body/decay shaping; primary pitch reference |

---

## 2. System Requirements & Installation

| Item | Requirement |
|---|---|
| **OS** | Windows 10 / 11 (64-bit) |
| **Format** | VST3 / Standalone |
| **CPU** | AVX2 required (Intel Haswell 2013+ / AMD Ryzen 2017+) |
| **RAM** | 256 MB minimum |
| **Disk** | 50 MB |
| **Recommended DAW** | Ableton Live 11 / 12 |

### Installation

1. Download the latest `ANATOMY.vst3` from the [Releases page](https://github.com/OTODESK4193/ANATOMY/releases/latest).
2. Copy the `ANATOMY.vst3` folder to `C:\Program Files\Common Files\VST3\`.
3. Rescan plug-ins in Ableton Live (or your DAW).

---

## 3. Interface Overview

```
┌─────────────────────────────────────────────────────────────────────────┐
│ ANATOMY V2.0.0  [◀|PRESET|▶|SAVE|A|B]  [OLED] [METER] [INIT][LOAD][◀][▶][RST][100%][Theme] │
├─────────────────────────────────────────────────────────────────────────┤
│ SPLICE/SAMPLER ENGINE: [TIME|HYBRID|SAMPLER]  |  Split Axes or ENV/P&L  │
├───────────────────────────────────┬─────────────────────────────────────┤
│ CH.01 FULLMIX [MUTATE][EXP][BFR]  │ CH.02 LAYER  [BROWSE..][L|M|S][SNP] │
│ (Draggable LS/LE/XF when Looping) │ [REV|Ø] | [MATCH]  [MAIN|MIX] 3Knobs│
├───────────────────────────────────┼─────────────────────────────────────┤
│ CH.03 TRANSIENT [BROWSE..][L|M|S] │ CH.04 TONAL  [BROWSE..][L|M|S][SNP] │
│ [PITCH/RSMP] [GAIN] [REV|Ø] [M/M] │ [OFFSET][REL][PITCH/STRC][GAIN][M/M]│
├───────────────────────────────────┴─────────────────────────────────────┤
│ [TRANSIENT FX | TONAL FX | LAYER FX | FULL MIX FX]  S01->S06 (D&D Order)│
│ [Inspector: Selected slot parameters + live dynamic visualizer]         │
└─────────────────────────────────────────────────────────────────────────┘
```

- **Header**: Preset navigation `[◀ | PRESET | ▶ | SAVE]`, full-audio `A / B` snapshots, OLED display (`SR` / `LEN` / file), L/R LED meter, `INIT`, `LOAD`, `◀/▶`, `RST`, `100%` scale preset, and 12-theme selector.
- **Default FX**: `FULL MIX FX` slot **`S06`** defaults to **`Limiter` (`Limit` / `Mix 100%` / `Ceiling -1.0 dB` / `In Gain 0.0 dB`)** to guard peak levels.

---

## 4. Quick Start Guide

1. **Load audio**: Drag & drop WAV / AIFF / FLAC / MP3 onto the window (or use `LOAD` / `BROWSE`).
2. **Check separation**: Audition lanes with **`S` (Solo)** / **`M` (Mute)** and switch between `TIME` and `HYBRID`.
3. **Sculpt & Mix**: Shape pitch/offsets on `MAIN`, `PAN`/`WID`/`HPF`/`LPF`/`DUCK` on `MIX`, and insert up to 6 effects per lane.
4. **Explore**: Click **`MUTATE`** to randomize unlocked lanes (right-click → `Undo Last Mutate`).
5. **Play or Export**: Perform via MIDI in `SAMPLER` mode, or drag rendered 32-bit float WAVs into your DAW using `EXP` / `EXPORT`.

---

## 5. Engine Modes (TIME / HYBRID / SAMPLER)

### 5.1 `TIME` (cos² Crossfade Separation)

- `CLICK HOLD (0.0–50.0 ms, default 10.0)`
- `SUSTAIN FADE-IN (1.0–100.0 ms, default 5.0)`
- Guarantees `Transient(t) + Tonal(t) == Original(t)` (null error `0.0000`).

### 5.2 `HYBRID` (4D Multi-Scale Spectral Separation)

| Parameter | Range | Default | Description |
|---|---|---|---|
| **SPLIT (%)** | `-100 – +100` | `0` | Tonal ↔ Transient balance |
| **FOCUS (%)** | `0 – 100` | `55` | Spectral mask sharpness |
| **NOISE (%)** | `-100 – +100` | `0` | Noise routing (Tonal / Auto / Transient) |
| **TIGHT (%)** | `0 – 100` | `50` | De-ring / gate tightness |

Displays live profile gauges (**`1SH`** one-shot / **`PLY`** polyphonic / **`SWP`** pitch sweep).

### 5.3 `SAMPLER` (Playable MIDI Instrument)

Header badge displays the active source (**`SRC: TIME`** or **`SRC: HYBRID`**).

- **Playback & Voicing**: `REPITCH` / `STRETCH` (Signalsmith Stretch) and `MONO` / `POLY 12`.
- **`ENV` Sub-Tab**:
  - **`ROOT` (`C1–C7`, default `C4`)** + one-shot **`AUTO`** button: analyzes `customTonalBuffer` → `rawInputBuffer` → `tonalBufferUI` via enhanced YIN / filename key parsing. Neutral appearance when idle; disabled when empty; flashes result (`C#3`) or **`N/A`** (resetting Root to **`C4`**) for 1.8 s.
  - **`ATK` (`0–2000 ms`, `2.0`) / `DEC` (`1–5000 ms`, `250`) / `SUS` (`0–100%`, `100%`) / `REL` (`1–5000 ms`, `180`) / `CRV` (`-1..+1`, `0`)**: Anti-click raised-cosine ADSR with live curve preview.
- **`P&L` Sub-Tab**:
  - **`P.AMT` (`-48..+48 st`, `0.0`) / `P.DEC` (`1–1000 ms`, `40.0`)**: Exponential pitch envelope (`τ = dec / 3.5`).
  - **`LOOP` (`ON/OFF`, `OFF`) / `L.STR` (`0–99.8%`, `20%`) / `L.END` (`0.2–100%`, `70%`) / `XFADE` (`0–45%`, `5%`)**: First-pass Start → End, then equal-power `cos/sin` crossfade loop (`min span: 32 samples`). Live preview on the right.

---

## 6. Lane Controls (MAIN / MIX / Auto-Duck)

### 6.1 Common Strip

- **`L` / `M` / `S`**: Lock (protect from `MUTATE`) / Mute / Solo.
- **`SNAP`**: Zero-cross snapping toggle.
- **`BROWSE` / `DIR` / `RND` / `◀` / `▶` / `RST` / `EXP`**: Smart Browser, folder manager, random roll (right-click previous), neighbor nav, clear, and drag-export WAV.

### 6.2 `MAIN` Sub-Tab

- **CH.03 TRANSIENT**: `PITCH (-12..+12 st)`, `RSMP/STRC` (default `Resample`), `GAIN (-60..+6 dB)`, `REV` / `Ø`
- **CH.04 TONAL**: `OFFSET (-500..+500 ms)`, `RELEASE (10–5000 ms, default 500)`, `PITCH`, `RSMP/STRC` (default `Stretch`), `GAIN`
- **CH.02 LAYER**: `OFFSET (0–500 ms)`, `PITCH`, `RSMP/STRC` (default `Stretch`), `GAIN`, `REV` / `Ø` | **`MATCH`** (one-shot action button)
  - Separated from `REV`/`Ø` by a vertical divider; disabled when Layer or reference is empty.
  - Flashes shortest semitone shift (`+2.0st`) on success, or **`N/A`** while resetting `layerPitch` to **`±0.0 st`** on uncertain pitch.

### 6.3 `MIX` Sub-Tab (LED dot flags modified inactive tab)

| Control | Range | Default | Description |
|---|---|---|---|
| **PAN** | `L100 – C – R100` | `C` | 0 dB-center balance pan |
| **WID** | `0 – 200%` | `100%` | M/S stereo width (`0%` mono, `200%` wide) |
| **HPF** | `20 – 2000 Hz` | `OFF` | 12 dB/oct TPT-SVF high-pass (bypass at min) |
| **LPF** | `200 – 20000 Hz` | `OFF` | 12 dB/oct TPT-SVF low-pass (bypass at max) |
| **DUCK** *(Tonal/Layer)* | `0 – 100%` | `OFF` | Dual-envelope transient Auto-Duck amount |
| **D.REL** *(Tonal/Layer)* | `10 – 300 ms` | `80 ms` | Individual release time (95% recovery at `D.REL`) |
| **REV / Ø** | `ON / OFF` | `OFF` | Reverse audio buffer / 180° polarity invert |

---

## 7. Waveform Displays, Zoom, Markers & Loop Handles

- **Native Lane Timelines**: `CH.02/03/04` display unshifted native timelines so Start/End markers never drift; `CH.01 FULLMIX` shows the aligned, post-duck mix waveform.
- **Click-to-Expand Overlay**: Click any waveform to open the full overlay (`+`/`-`/`FIT`/`1:1`/`SNAP`/`EXPORT`/`CLOSE`, wheel zoom, `Esc` to close).
- **Anchored Start/End Fades**: Dragging Start/End markers adjusts fades relatively (`Shift` temporarily bypasses `SNAP`).
- **Draggable Sampler Loop (`CH.01 FULLMIX` & Expanded View)**: When in `SAMPLER` mode with `LOOP ON`, **`LS`**, **`LE`**, and the **`XF`** handle dot are directly draggable and aligned to the canonical playhead length, showing a ghost source band, `cos`/`sin` crossfade curves, `XF XXms` pill, and drag HUD telemetry.
- **`MUTATE` (`CH.01 FULLMIX`)**: Randomizes unlocked lanes from shared libraries. Right-click options: `Undo Last Mutate`, `Include Pitch (±4 st)` (default **OFF**), `Include Offset` (ON), `Include Filter` (OFF), `Include Pan / Width` (OFF).

---

## 8. Smart Sample Browser, Preset Browser & A/B Snapshots

### 8.1 Smart Sample Browser (`BROWSE`)

Shared multi-folder library, instant search, **7-tag acoustic auto-tagging** (`TRANSIENT`/`TONAL`/`BASS`/`PERC`/`LOOP`/`FX`/`TEXTURE`), `KEEP`, audition player (**40% default volume**), and AppleDouble (`._*`) filtering.

### 8.2 Preset Browser (`PRESET` / `SAVE`)

- Storage: `%APPDATA%\OTODESK\ANATOMY\Presets\*.anat`
- Formats: **`REF`** (lightweight path reference, default) or **`EMB`** (portable embedded audio).
- Search, `ALL`/`REF`/`EMB` filters, sort, `EXPORT`/`IMPORT`/`DELETE`/`FOLDER`, and right-click context menu.

### 8.3 Full-Audio `A / B` Snapshots

`A` and `B` store **all 6 audio buffers**, sample rates, offsets, fades, locks, separation modes, and FX layouts for instant non-destructive comparison. Switching to `B` for the first time automatically clones `A`.

---

## 9. Working with Effects & Reference (8 DSP Modules)

Each lane provides **6 reorderable slots (`S01 -> S06`)**. Drag slot headers to reorder in real time; click a slot to edit details and view its live visualizer in the Inspector below.

| Effect | Parameters (Range / Default) |
|---|---|
| **Saturation** | 10 ADAA modes (`Soft Tanh`–`Cubic`), `Drive` `1–16` (`2.0`), `Trim` `-12..+12 dB` (`0`), `Pre HPF` `20–2000 Hz` (`20`), `Dry/Wet` `0–1` (`0`) |
| **BitCrusher** | `Bits` `2–24` (`8`), `Downsample` `1–32x` (`4`), `Jitter` `0–1` (`0`), `Dry/Wet` `0–1` (`0`) |
| **Noise Generator** | `WHITE`/`PINK`/`BROWN`/`BLUE`, `Decay` `1–1000 ms` (`100`), `Attack` `0–50 ms` (`0`), `Gain` `-60..0 dB` (`0`), `BP Freq` `0–4000 Hz` (`0`), `Dry/Wet` `0–1` (`0`) |
| **OTT (OTT×2)** | Cascaded Stage 1/2 (`OTT2 ON`), `Depth` `0–1` (`0`), `Time` `0.1–10` (`1.35`), X-Over `L/M 40–1000` (`140`) / `M/H 1000–15000` (`3800`), `Gate` `-70..-20 dBFS` (`-45`), `Phase` `Color/Align` (`Align`), per-band `Up/Down/Gain`, live band meters |
| **Glue Compressor** | `Thr` `-40..0 dBFS` (`-18`), `Ratio` `1–20` (`2`), `Atk` `1–100 ms` (`30`), `Rel` `10–1000 ms` (`200`), `Makeup` `-12..+12 dB` (`0`), `Mix` `0–1` (`0`), live GR meter |
| **Limiter** | `Mode` `Limit/Clip` (`Limit`), `In Gain` `0–24 dB` (`0`), `Ceiling` `-24..0 dB` (FullMix: `-1.0`, others: `-0.1`), `Mix` `0–1` (FullMix S06: `1.0`, others: `0.0`), live GR meter |
| **Transient Shaper** | `Attack` `-1..+1` (`0`), `Sustain` `-1..+1` (`0`), `Mix` `0–1` (`0`) |
| **AP_Filter** | `Mode` `×1/×2/×4` (up to **128-stage** Cytomic TPT-SVF all-pass), `Freq` `20–20000 Hz` (`200`), `Amount` `0–32` (`8`), `Pinch (Q)` `0.5–10.0` (`0.707`), `Out Gain` `-12..+12 dB` (`0`), `Safety Clip` (`ON`), `Mix` `0–1` (`1.0`, inactive slot by default), live group-delay viewer |

---

## 10. Stem Export & DAW Drag Output

Use each lane's **`EXP`** button (`EXPORT` on `CH.01`) to drag offline-rendered **32-bit float WAV** files (with all FX, MIX, Auto-Duck, and offsets applied) directly into your DAW or sampler.

---

## 11. Themes, Resize & DAW Project Save / Restore

- **12 Themes**: `Ableton Light` (default), `Lab Carbon`, `Midnight`, `Sakura`, `Ocean`, `Forest`, `Sunset`, `Mono`, `Neon`, `Vaporwave`, `Amber`, `Arctic`.
- **Resizable Window**: `1000×740` – `1680×1240` (header preset `100%` / `120%` / `135%`).
- **Session Save / Restore**: Automatically saves and restores all audio buffers, custom samples, parameters, trims/fades, locks, separation modes, and FX slot layouts (backward-compatible with earlier state versions).

---

## 12. Workflows & Creative Tips

1. **Carving Space for Transients**: Set `DUCK` to `50–80%` and `D.REL` to `40–100 ms` on `TONAL` or `LAYER` `MIX` tabs to duck only on sharp attacks without attenuating steady bleed.
2. **Instant Key Matching**: Load a tonal layer into `CH.02 LAYER` and click `MATCH` to apply the shortest semitone shift (`N/A` resets safely to `±0.0 st`).
3. **Micro-Loop Synthesis**: Enable `LOOP` in `SAMPLER` mode, expand `CH.01 FULLMIX`, drag `LE` near `LS` (down to 32 samples), and adjust the `XF` dot for pitched tones from percussion.
4. **Laser Dispersing**: Insert `AP_Filter` (`×2`/`×4`, `Pinch 2–10`) on `TRANSIENT` or `FULLMIX` to smear phase into sci-fi kicks and snaps.

---

## 13. Troubleshooting

- **`AUTO` / `MATCH` displays `N/A`**: Unpitched percussive/noisy sounds cannot be reliably tracked by YIN. Use tonal audio or key-tagged filenames (e.g. `Bass_C#2.wav`, `Pad_Am.wav`). On `N/A`, values safely reset to `C4` / `±0.0 st`.
- **`MUTATE` does not change pitch**: `Include Pitch (±4 st)` defaults to **OFF** in V2.0.0. Enable it in the `MUTATE` right-click menu if desired.
- **Plugin missing in DAW**: Confirm `C:\Program Files\Common Files\VST3\ANATOMY.vst3`, rescan plug-ins, and verify a 64-bit AVX2 host.
- **No sound / one side only**: Check `M`/`S`, `PAN`, `HPF`/`LPF`, and `BEFORE`.

---

## 14. Technical Specifications

| Item | Specification |
|---|---|
| Precision / Output | 32-bit float / Stereo |
| Sample Rates | 44.1 / 48 / 88.2 / 96 kHz (tested up to 192 kHz) |
| Latency | `0 samples` (Signalsmith Stretch zero-latency transient preset) |
| Parameters | 318 (`pluginval` Strictness 10 verified) |
| Automated Tests | `Hybrid4DTest` Tests 1–12 passed |
| Real-Time Safety | Zero `processBlock` allocation/locks, lock-free atomics, `ScopedNoDenormals`, sample-rate mismatch failsafe |

---

*ANATOMY User Manual v2.0.0 | Developer: @OTODESK | Framework: JUCE 9.0.x | Target: Ableton Live 11 / 12*
