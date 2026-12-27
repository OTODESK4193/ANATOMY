# ANATOMY
![Release](https://img.shields.io/badge/release-v2.0.0-blue)
![License](https://img.shields.io/badge/license-AGPLv3-green)
![JUCE](https://img.shields.io/badge/JUCE-9.0.x-blue)
![Platform](https://img.shields.io/badge/platform-Windows%2064bit-lightgrey)
![Downloads](https://img.shields.io/github/downloads/OTODESK4193/ANATOMY/total.svg)

---

### **[V2.0.0] - 2026-12-27 (Precision Acoustic Lab & Playable Sampler Edition)**
Major release consolidating all V1.3.x architectural upgrades and the full 5-phase creative sound design roadmap:

- **3-Mode Splice & Sampler Engine** (`TIME` / `HYBRID 4D` / `SAMPLER`):
  - **TIME**: Mathematical cos² crossfade split (`Trans + Tonal = Original`, null-test perfect reconstruction).
  - **HYBRID 4D**: Multi-scale spectral separation (`SPLIT`, `FOCUS`, `NOISE`, `TIGHT`) with real-time 3-bar profile gauges (`1SH`, `PLY`, `SWP`).
  - **SAMPLER**: Playable MIDI instrument (`REPITCH` / `STRETCH`, `MONO` / `POLY 12`, `SRC: TIME` / `SRC: HYBRID` badge), raised-cosine anti-click ADSR with live curve preview (`ENV`), **Pitch Envelope** (`P.AMT` ±48 st / `P.DEC` 1–1000 ms), and **Equal-Power Crossfade Loop** (`LOOP`, `L.STR`, `L.END`, `XFADE`) with direct waveform dragging (`LS` / `LE` / `XF`, min 32 samples, cos/sin dual curve & ghost band visualization).
- **4-Lane Mixing Architecture** (`CH.01 FULLMIX`, `CH.02 LAYER`, `CH.03 TRANSIENT`, `CH.04 TONAL`):
  - Compact `[ L | M | S ]` (Lock / Mute / Solo) strip on all source lanes.
  - Unified `[ MAIN | MIX ]` sub-tabs with dirty-state LED indicators adding per-lane `PAN`, `WIDTH` (0–200% M/S), 12 dB/oct TPT-SVF `HPF` / `LPF`, `REV` (buffer reverse), and `Ø` (polarity invert).
  - **Dual-Envelope Transient Auto-Duck** (`DUCK` & individual `D.REL` 10–300 ms) on `Tonal` and `Layer` triggered by `Transient` attacks without shrinking steady bleed.
  - **Signalsmith Stretch** per-lane `RESAMPLE` / `STRETCH` toggle with zero-latency transient fast preset.
- **PitchAnalyzer (`AUTO` / `MATCH`) & `MUTATE`**:
  - Enhanced YIN pitch engine (DC removal, peak normalization, adaptive 2x/4x decimation, `clarity² × rms` weighted semitone cluster mode, 3-tier filename key parsing) with one-shot feedback buttons (`C#3` / `+2.0st` / `N/A`), un-loaded gray-out, and safe `N/A` reset (`Root → C4`, `Layer Pitch → ±0.0 st`).
  - Lock-aware **`MUTATE`** randomizer on `CH.01 FULLMIX` with right-click options (`Undo Last Mutate`, `Include Pitch` default OFF, `Include Offset`, `Include Filter`, `Include Pan / Width`).
- **Preset & Sample Browsers + Full Audio A/B Snapshots**:
  - Header `[ ◀ | PRESET | ▶ | SAVE | A | B ]` bar with `PresetBrowserOverlay` supporting **Lightweight (`REF`)** and **Portable (`EMB`, embedded audio)** `.anat` presets.
  - Non-destructive `A / B` snapshots storing **all 6 audio buffers**, sample rates, offsets, fades, locks, and FX layouts.
  - Shared-library **`SampleBrowserOverlay`** with 7-tag acoustic auto-tagging, 40% default audition volume, multi-folder `DIR` management, `RND` (right-click undo), and AppleDouble (`._*`) filtering.
- **Expanded 8-Effect Modular Signal Bus (6 Slots × 4 Lanes = 24 Slots)**:
  - Added **`AP_Filter`** (Kilohearts Disperser-style `×1`/`×2`/`×4`, up to **128-stage** Cytomic TPT-SVF all-pass filter with live group-delay viewer and extreme Q up to 10.0) and **`Transient Shaper`**.
  - Default `FullMix S06 Limiter` (`Limit` / `Mix 100%` / `Ceiling -1.0 dB` / `In Gain 0.0 dB`).
  - Drag-to-reorder slot cards (`S01 -> S06`), live dynamic OTT / Glue / Limiter meters, and 10-mode ADAA Saturation.
- **Precision Acoustic Lab GUI**:
  - 12 curated themes (**`Ableton Light`** default + `Lab Carbon`, `Midnight`, `Sakura`, `Ocean`, `Forest`, `Sunset`, `Mono`, `Neon`, `Vaporwave`, `Amber`, `Arctic`).
  - Resizable window (`1000×740` – `1680×1240`, header `100%`/`120%`/`135%` preset), click-to-expand waveform overlay with anchored Start/End fades, native-timeline lane displays (no marker drift), and canonical playhead/loop synchronization.
- **Quality Verification**:
  - `Hybrid4DTest` expanded to **Tests 1–12** (all passed, including `LaneMixProcessor`, `AutoDuckFollower`, `PitchAnalyzer`, and Sampler Pitch Env / Crossfade Loop).
  - Validated with **`pluginval` Strictness 10** (`SUCCESS`, 318 parameters) and zero warnings in `Source/`.

---

### **[V1.2.0] - 2026-09-06 (OTT×2 Dual-Stage & Workflow Upgrade)**
- **Dual-Stage OTT×2 Architecture**: Ported MULTI-OTO DSP engine with cascaded Stage 1 & Stage 2 processing, 4th-order Linkwitz-Riley crossovers, AVX2 SIMD RMS detection, per-band dynamics, and Align Phase mode.
- **Waveform Interaction & Stability**: Resolved Windows wait-cursor freezes via smart anchoring and widened hitboxes for end markers across all lanes.
- **FX Rack & UI Enhancements**: Added dedicated dual-knob Stage 1 / Stage 2 controls on FX cards, expanded Phase Mode selection, and bi-directional Crossover Link synchronization.

---

### **[V1.1.0] - 2026-08-22 (Granular Style Modern Edition)**
- **4 Lane Architecture**: Introduced a new `Layer` lane with Pitch/Gain control, expanding sound design capabilities alongside FullMix, Transient, and Tonal lanes.
- **High-Precision Pitch & Transient Engine**: Upgraded pitch shifting and stereo-linked dual-branch Transient Shaper.
- **Advanced Dynamics**: `Limiter` `IN GAIN` (0.0 to +24.0 dB) and `MODE` (`Limit` / `Clip`).
- **GUI & Stability**: Resolved multi-instance and shutdown crashes.

---

## **IMPORTANT: Audio Safety Notice**

> **This plugin can generate LOUD audio output. HEARING PROTECTION IS YOUR RESPONSIBILITY.**
>
> * Always monitor output levels carefully when using speakers or headphones
> * Start with LOW volume and gradually increase
> * **NEVER wear headphones at maximum volume**
> * Take regular breaks during extended use
> * Prolonged exposure to loud sound (≥85 dB SPL) causes permanent hearing loss
> * By using this plugin, you assume FULL responsibility for your hearing safety and equipment protection
>
> **For detailed safety information, see the [Disclaimer](#disclaimer) section.**

---

<p align="center">
  <img src="Source/Assets/Screenshot_V2.jpg" alt="ANATOMY V2.0.0 — Hybrid 4D & Limiter (Ableton Light)" width="820"><br>
  <sub><b>HYBRID 4D Separation &amp; Default S06 Limiter (Ableton Light)</b></sub>
</p>

<p align="center">
  <img src="Source/Assets/Screenshot_Sampler.jpg" alt="ANATOMY V2.0.0 — Sampler P&L Loop & AP_Filter" width="405">
  &nbsp;
  <img src="Source/Assets/Screenshot_Mix.jpg" alt="ANATOMY V2.0.0 — Per-Lane MIX, Auto-Duck & OTTx2" width="405"><br>
  <sub><b>Left:</b> SAMPLER Mode (P&amp;L Crossfade Loop + AP_Filter 32-Stage Group Delay) &nbsp;|&nbsp; <b>Right:</b> Per-Lane MIX, Auto-Duck &amp; OTT×2</sub>
</p>

## Overview

**ANATOMY** is a high-performance, open-source **VST3 & Standalone** sound design lab that dissects audio into **Transient**, **Tonal**, and custom **Layer** lanes — using either mathematical **cos² Time-Domain** or **4D Multi-Scale Hybrid Spectral** separation — and lets you sculpt each component with independent mixing, dual-envelope Auto-Duck, 6-slot modular FX chains, and a playable **Mono / Poly 12 Sampler Engine** with Pitch Envelope and Crossfade Loop.

### Core Workflow

1. **Load or Browse** an audio file (WAV / AIFF / FLAC / MP3) via drag-and-drop, `LOAD`, or the Smart Sample Browser.
2. **Separate** using `TIME` (cos² perfect reconstruction) or `HYBRID` (4D spectral decomposition).
3. **Sculpt & Layer** via per-lane `MAIN` / `MIX` controls, `RESAMPLE` / `STRETCH`, `Auto-Duck`, `AUTO` / `MATCH` pitch tools, and `MUTATE`.
4. **Process** each of the 4 lanes through independent 6-slot drag-and-drop FX buses (`S01 -> S06`, 8 DSP modules available).
5. **Play or Export**: Perform chromatically in **`SAMPLER`** mode (with ADSR, Pitch Env & Crossfade Loop) or export 32-bit float WAV stems directly to your DAW via `EXP` / `EXPORT`.

All loaded audio data, custom lane samples, separation states, FX layouts, trim/fade markers, and parameters are **automatically saved and restored** with your DAW project session.

## Demo Videos

<p align="center">
  <b>Introduction</b><br>
  <a href="https://youtu.be/eWfDeOArrfU">
    <img src="Source/Assets/youtube.jpg"
         alt="ANATOMY - Introduction" width="640" height="360">
  </a>
</p>

## Key Features

- **3 Engine Modes**: `TIME` (cos² crossfade), `HYBRID` (4D spectral with `1SH`/`PLY`/`SWP` gauges), and `SAMPLER` (`REPITCH`/`STRETCH`, `MONO`/`POLY 12`, `ENV` + `P&L` sub-tabs).
- **4 Signal Lanes**: `CH.01 FULLMIX`, `CH.02 LAYER`, `CH.03 TRANSIENT`, `CH.04 TONAL` — each with independent waveforms, markers, fades, zero-cross `SNAP`, `EXP`, and FX bus.
- **Per-Lane Mixing & Sidechain**: `L | M | S` pills, `MAIN | MIX` sub-tabs (`PAN`, `WIDTH`, `HPF`, `LPF`, `REV`, `Ø`), and transient-triggered `Auto-Duck` (`DUCK` + individual `D.REL`).
- **One-Shot Pitch Intelligence**: `PitchAnalyzer` (`AUTO` root detection & `MATCH` key alignment) with instant visual result badges (`C#3`, `+2.0st`, `N/A`) and safe fallback (`C4` / `±0.0 st`).
- **Creative Randomization**: Lock-aware `MUTATE` button with right-click options and `Undo Last Mutate`.
- **Modular 6-Slot FX Rack (8 DSP Modules)**: `Saturation` (10 modes), `BitCrusher`, `Noise Generator`, `OTT` (Dual-Stage OTT×2), `Glue Compressor`, `Limiter`, `Transient Shaper`, and `AP_Filter` (up to 128-stage all-pass disperser).
- **Preset & Sample Management**: `.anat` preset browser (`REF` lightweight / `EMB` embedded audio), full-audio `A/B` snapshot comparison, and smart sample browser with 7-tag auto-classification.
- **Precision Acoustic Lab GUI**: 12 themes (`Ableton Light` default), resizable `1000×740`–`1680×1240`, click-to-expand waveform overlay, and direct-draggable `LS` / `LE` / `XF` loop handles.

---

## Signal Flow

```
Audio Input (FullMix / Drag & Drop / Smart Browser)
    │
    ├─► [Engine Mode: TIME (cos²) | HYBRID 4D (Spectral)]
    │   ├── CH.03 TRANSIENT ──► [Pitch/Mode] ──► [FX S01..S06] ──► [MIX: HPF/LPF/Wid/Pan/Ø] ──┐
    │   ├── CH.04 TONAL     ──► [Delay/Pitch] ─► [FX S01..S06] ──► [MIX + Auto-Duck]         ├──► CH.01 FULLMIX
    │   └── CH.02 LAYER     ──► [Offset/Pitch] ► [FX S01..S06] ──► [MIX + Auto-Duck]         ┘    │
    │                                                                                             ▼
    ├─► [CH.01 FULLMIX FX S01..S06 (Default S06: Limiter Limit / 100% / -1.0 dB)] ◄──────────────┘
    │
    ├─► [SAMPLER Mode (uses SRC: TIME or HYBRID)]
    │   └── MIDI In ──► Pitch Env + ADSR + Crossfade Loop (Mono / Poly 12, Repitch / Stretch)
    │
    ├─► [BEFORE / AFTER A/B Bypass] & [Stem Export / Drag WAV]
    └─► Stereo Output (L/R)
```

---

## Parameter Reference

### Engine & Sampler Parameters

| Parameter | Range | Default | Description |
|---|---|---|---|
| Separation Mode | `Time` / `Hybrid` / `Sampler` | `Hybrid` | Engine operating mode |
| Click Hold (ms) | `0.0 – 50.0 ms` | `10.0` | Time mode transient hold window |
| Sustain Fade-In (ms) | `1.0 – 100.0 ms` | `5.0` | Time mode cos² crossfade duration |
| Hybrid Split / Focus / Noise / Tight | `-100..100` / `0..100` / `-100..100` / `0..100 %` | `0 / 55 / 0 / 50` | 4D spectral separation axes |
| Sampler Pitch / Voicing | `Repitch`/`Stretch`, `Mono`/`Poly 12` | `Repitch`, `Poly` | Keyboard playback engine & voicing |
| Sampler Root Note | `MIDI 24 – 96` (`C1 – C7`) | `60` (`C4`) | Unity-pitch root key (`AUTO` one-shot detect) |
| Sampler ADSR + Curve | `A 0–2000`, `D 1–5000`, `S 0–100%`, `R 1–5000 ms`, `CRV -1..+1` | `2 / 250 / 100% / 180 / 0` | Raised-cosine anti-click envelope |
| Sampler Pitch Env (`P.AMT` / `P.DEC`) | `-48..+48 st` / `1..1000 ms` | `0.0 st` / `40.0 ms` | Exponential pitch attack envelope |
| Sampler Loop (`LOOP` / `L.STR` / `L.END` / `XFADE`) | `ON/OFF` / `0–99.8%` / `0.2–100%` / `0–45%` | `OFF` / `20%` / `70%` / `5%` | Equal-power cos/sin crossfade loop (min 32 smp) |

### Lane `MAIN` / `MIX` / `Auto-Duck` Parameters

| Parameter | Range | Default | Description |
|---|---|---|---|
| Pitch (Trans / Tonal / Layer) | `-12.0 – +12.0 st` | `0.0` | Per-lane pitch shift (`RESAMPLE` / `STRETCH`) |
| Pitch Mode | `Resample` / `Stretch` | Trans: `Resample`, Tonal/Layer: `Stretch` | Per-lane Signalsmith Stretch toggle |
| Mix Gain (Trans / Tonal / Layer) | `-60.0 – +6.0 dB` | `0.0` | Per-lane output gain |
| Mute (`M`) | `ON / OFF` | `OFF` | Per-lane mute (overridden by Solo) |
| Tonal Release (ms) | `10 – 5000 ms` | `500` | Tonal tail release |
| Tonal Offset (ms) | `-500 – +500 ms` | `0.0` | Shifts tonal start relative to transient |
| Layer Offset (ms) | `0 – 500 ms` | `0.0` | Delays custom layer start |
| `PAN` / `WID` | `L100–C–R100` / `0–200%` | `C` / `100%` | 0 dB-center balance pan & M/S width (exact bypass) |
| `HPF` / `LPF` | `20–2000 Hz` / `200–20000 Hz` | `OFF` | 12 dB/oct TPT-SVF filters (exact bypass at ends) |
| `REV` / `Ø` | `ON / OFF` | `OFF` | Buffer reverse / 180° polarity invert |
| `DUCK` / `D.REL` (Tonal & Layer) | `0–100%` / `10–300 ms` | `OFF` / `80 ms` | Dual-envelope transient Auto-Duck & release |

### Modular FX Suite (8 Effects × 6 Slots × 4 Lanes)

| Effect | Key Parameters (Range / Default) |
|---|---|
| **Saturation** | 10 ADAA modes (`Soft Tanh`, `Hard Clip`, `Triode`, `Tape`, `Transformer`, `JFET`, `BJT`, `Wavefold`, `Exciter`, `Cubic`), `Drive` `1–16` (`2.0`), `Trim` `-12..+12 dB` (`0`), `Pre HPF` `20–2000 Hz` (`20`), `Mix` `0–1` (`0`) |
| **BitCrusher** | `Bits` `2–24` (`8`), `Downsample` `1–32x` (`4`), `Jitter` `0–1` (`0`), `Mix` `0–1` (`0`) |
| **Noise** | `Type` `WHITE/PINK/BROWN/BLUE`, `Decay` `1–1000 ms` (`100`), `Attack` `0–50 ms` (`0`), `Gain` `-60..0 dB` (`0`), `BP Freq` `0–4000 Hz` (`0`), `Mix` `0–1` (`0`) |
| **OTT (OTT×2)** | Dual cascaded Stage 1 & 2 (`OTT2 ON`), `Depth` `0–1` (`0`), `Time` `0.1–10` (`1.35`), X-Over `L/M 40–1000 Hz` (`140`), `M/H 1000–15000 Hz` (`3800`), `Gate` `-70..-20 dBFS` (`-45`), `Phase` `Color/Align` (`Align`), per-band `Up/Down/Gain` |
| **Glue** | `Thr` `-40..0 dBFS` (`-18`), `Ratio` `1–20` (`2`), `Atk` `1–100 ms` (`30`), `Rel` `10–1000 ms` (`200`), `Makeup` `-12..+12 dB` (`0`), `Mix` `0–1` (`0`) |
| **Limiter** | `Mode` `Limit/Clip` (`Limit`), `In Gain` `0–24 dB` (`0`), `Ceiling` `-24..0 dB` (FullMix: `-1.0`, others: `-0.1`), `Mix` `0–1` (FullMix S06: `1.0`, others: `0.0`) |
| **Transient Shaper** | `Attack` `-1..+1` (`0`), `Sustain` `-1..+1` (`0`), `Mix` `0–1` (`0`) |
| **AP_Filter** | `Mode` `×1/×2/×4` (`×1`, up to 128 stages), `Freq` `20–20000 Hz` (`200`), `Amount` `0–32` (`8`), `Pinch (Q)` `0.5–10.0` (`0.707`), `Out Gain` `-12..+12 dB` (`0`), `Safety Clip` (`ON`), `Mix` `0–1` (`1.0`, slot inactive by default) |

---

## User Guide

Comprehensive manuals covering every control, workflow, and parameter are included in this repository:

[ ![Manual Markdown (JP)](https://img.shields.io/badge/Manual-Markdown_(JP)-blue?style=for-the-badge&logo=markdown) ](Source/Assets/ANATOMY_UserManual_JP.md)
[ ![Manual Markdown (EN)](https://img.shields.io/badge/Manual-Markdown_(EN)-blue?style=for-the-badge&logo=markdown) ](Source/Assets/ANATOMY_UserManual_EN.md)

---

## Installation

1. Download the latest `ANATOMY.vst3` (and optional Standalone `ANATOMY.exe`) from the [Releases](https://github.com/OTODESK4193/ANATOMY/releases/latest) page.
2. Copy the `ANATOMY.vst3` folder to:
   ```
   C:\Program Files\Common Files\VST3\
   ```
3. Rescan plugins in Ableton Live (or your DAW).

## System Requirements

* **OS:** Windows 10 / Windows 11 (64-bit)
* **Format:** VST3 / Standalone
* **CPU:** AVX2 support required (Intel Haswell 2013+ / AMD Ryzen 2017+)
* **RAM:** 256 MB minimum
* **Disk:** 50 MB

> Verified in **Ableton Live 11 / 12** and validated with **`pluginval` Strictness 10**.

---

## Technical Architecture & Verification

- **DSP Modules**: `HpssSeparator`, `Hybrid4DSeparator`, `PitchShiftEngine` (Signalsmith Stretch), `SamplerAdsr`, `PitchAnalyzer` (enhanced YIN + 3-tier filename parsing), `LaneMixProcessor`, `AutoDuckFollower`, `SampleTagAnalyzer`, `ADAA_Saturation`, `BitCrusher`, `NoiseGenerator`, `OTT_Multiband`, `GlueCompressor`, `Limiter`, `TransientShaper`, `AllPassFilter` (Cytomic TPT-SVF, 128-stage SIMD).
- **Real-Time Safety**: Pre-allocated audio buffers, lock-free atomic snapshot/telemetry transfer, `ScopedNoDenormals`, sample-rate mismatch failsafe, and clean teardown for Ableton Live stability.
- **Automated Verification (`Tests/Hybrid4DTest.cpp`, Tests 1–12)**:
  - Hybrid 4D null-test reconstruction (`0.0000`), stereo coherence, knob response, 7-tag classification, AppleDouble filter & resampling, Signalsmith Stretch & zero-latency transient preset, 128-stage `AP_Filter` energy/group delay, `LaneMixProcessor` (bypass, M/S width, TPT filters, pan/polarity/reverse), `AutoDuckFollower` (transient dip/recovery vs bleed), `PitchAnalyzer` (440 Hz `0.10c`, DC/saw, 80 ms short tone, noise rejection, filename keys), and Sampler Pitch Env / Equal-Power Crossfade Loop energy conservation.

---

## Disclaimer

### Software Warranty

This software is provided "as-is", without any warranty of any kind. While extreme care has been taken to ensure real-time safety, audio stability, and Ableton Live compatibility through rigorous testing and professional DSP practices, unexpected behavior may still occur in edge cases or unsupported hosts. Use at your own risk in mission-critical production environments.

### Audio Output & Hearing Protection — Critical Notice

**This plugin can generate loud audio output. User bears sole responsibility for safe audio monitoring.**

* **HEARING DAMAGE RISK:** Prolonged exposure to loud sound (≥85 dB SPL) can cause permanent hearing loss. This risk applies regardless of equipment type or volume settings.
* **SPEAKER / HEADPHONE USE:** Always monitor output levels carefully. Start with low volume and gradually increase. Never wear headphones at maximum volume. Take regular breaks during extended use.
* **SELF RESPONSIBILITY:** The user assumes complete and exclusive responsibility for setting appropriate monitoring levels, protecting their own hearing and that of others, equipment safety and damage risk, and all consequences of audio output usage.
* **NO LIABILITY:** The developer(s) and distributor(s) of this software assume no liability for hearing loss, tinnitus, or any physical harm, equipment damage due to audio output, or any injury or damage caused by improper use.
* **USE AT YOUR OWN RISK:** By using this plugin, you acknowledge and accept all audio-related risks inherent to audio production software.

---

**Your hearing is irreplaceable. Prioritize hearing protection at all times.**

---

## License

This project is licensed under the GNU Affero General Public License v3.0 (AGPLv3) - see the [LICENSE](LICENSE) file for details.
This software is built using the **JUCE 9** framework (with MIT-licensed **Signalsmith Stretch**). In accordance with JUCE's open-source licensing terms, this entire project is distributed under the AGPLv3.

## Credits

**Developer:** @OTODESK

**Music Production Background:** Electronic Music, Sound Design, DSP Engineering, JUCE plugin development

**Target DAW:** Ableton Live 11 / 12

**Framework:** JUCE 9.0.x

## Support

* **Social / Demo:** [@OTODESK](https://x.com/kijyoumusic)
* [![Website](https://img.shields.io/badge/Official%20Website-OTODESK-blue?style=for-the-badge)](https://otodesk4193.github.io/OTODESK_SITE/)

---

**Dissect your sound.**
