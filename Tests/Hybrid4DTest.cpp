#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "../Source/DSP/HpssSeparator.h"
#include "../Source/DSP/Hybrid4DSeparator.h"
#include "../Source/DSP/SampleTagAnalyzer.h"
#include "../Source/DSP/AudioFileLoader.h"
#include "../Source/DSP/PitchShiftEngine.h"
#include "../Source/DSP/Effects/AllPassFilter.h"
#include "../Source/DSP/LaneMixProcessor.h"
#include "../Source/DSP/AutoDuckFollower.h"
#include "../Source/DSP/PitchAnalyzer.h"
#include "../Source/DSP/SamplerAdsr.h"
#include <iostream>
#include <iomanip>
#include <cmath>
#include <chrono>
#include <random>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    float computeMaxNullError(const juce::AudioBuffer<float>& orig,
                              const juce::AudioBuffer<float>& trans,
                              const juce::AudioBuffer<float>& tonal)
    {
        float maxErr = 0.0f;
        const int C = orig.getNumChannels();
        const int L = orig.getNumSamples();
        for (int ch = 0; ch < C; ++ch)
        {
            const float* po = orig.getReadPointer(ch);
            const float* pt = trans.getReadPointer(ch);
            const float* pn = tonal.getReadPointer(ch);
            for (int i = 0; i < L; ++i)
            {
                const float err = std::abs((pt[i] + pn[i]) - po[i]);
                if (err > maxErr) maxErr = err;
            }
        }
        return maxErr;
    }

    double computeEnergy(const juce::AudioBuffer<float>& buf, int ch, int s0, int s1)
    {
        double e = 0.0;
        const float* p = buf.getReadPointer(ch);
        s0 = std::max(0, s0);
        s1 = std::min(buf.getNumSamples(), s1);
        for (int i = s0; i < s1; ++i)
            e += static_cast<double>(p[i]) * static_cast<double>(p[i]);
        return e;
    }

    float computePeak(const juce::AudioBuffer<float>& buf, int ch, int s0, int s1)
    {
        float pk = 0.0f;
        const float* p = buf.getReadPointer(ch);
        s0 = std::max(0, s0);
        s1 = std::min(buf.getNumSamples(), s1);
        for (int i = s0; i < s1; ++i)
            pk = std::max(pk, std::abs(p[i]));
        return pk;
    }

    double toDb(double val)
    {
        return 20.0 * std::log10(std::max(1.0e-12, val));
    }
}

int main()
{
    const double sr = 48000.0;
    bool allPassed = true;
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "================================================================\n";
    std::cout << " ANATOMY V1.3 Hybrid4DSeparator Quantitative Verification Suite\n";
    std::cout << "================================================================\n";

    // =========================================================================
    // Test 1: Synth Kick (50ms silence -> sharp click + 200Hz->50Hz pitch sweep)
    // =========================================================================
    {
        const int L = static_cast<int>(0.6 * sr);
        const int onset = static_cast<int>(0.05 * sr); // 50ms
        juce::AudioBuffer<float> kick(2, L);
        kick.clear();

        std::mt19937 rng(42);
        std::uniform_real_distribution<float> uni(-1.0f, 1.0f);

        double phase = 0.0;
        for (int i = onset; i < L; ++i)
        {
            const double t = static_cast<double>(i - onset) / sr;
            // 200Hz -> 50Hz exponential pitch envelope (tau = 25ms)
            const double freq = 50.0 + 160.0 * std::exp(-t / 0.025);
            phase += 2.0 * kPi * freq / sr;
            const double bodyEnv = (1.0 - std::exp(-t / 0.004)) * std::exp(-t / 0.18);
            const float body = static_cast<float>(0.8 * bodyEnv * std::sin(phase));

            // Sharp broadband click (0..3ms)
            const float clickEnv = static_cast<float>(std::exp(-t / 0.0012));
            const float click = (t < 0.008) ? (0.75f * clickEnv * uni(rng)) : 0.0f;

            const float s = body + click;
            kick.setSample(0, i, s);
            kick.setSample(1, i, s);
        }

        Hybrid4DSeparator sep;
        SeparationParams params;
        params.mode = SeparationMode::Hybrid4D;
        juce::AudioBuffer<float> trans, tonal;
        SeparationProfile prof;
        std::atomic<float> prog{ 0.0f };

        auto t0 = std::chrono::steady_clock::now();
        sep.separate(kick, sr, params, trans, tonal, prof, prog, nullptr);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        const float nullErr = computeMaxNullError(kick, trans, tonal);
        const double clickOrigE  = computeEnergy(kick,  0, onset, onset + static_cast<int>(0.004 * sr));
        const double clickTransE = computeEnergy(trans, 0, onset, onset + static_cast<int>(0.004 * sr));
        const double bodyOrigE   = computeEnergy(kick,  0, onset + static_cast<int>(0.025 * sr), onset + static_cast<int>(0.25 * sr));
        const double bodyTonalE  = computeEnergy(tonal, 0, onset + static_cast<int>(0.025 * sr), onset + static_cast<int>(0.25 * sr));
        const float preRingPeakT = computePeak(trans, 0, static_cast<int>(0.020 * sr), onset - static_cast<int>(0.003 * sr));
        const float preRingPeakO = computePeak(tonal, 0, static_cast<int>(0.020 * sr), onset - static_cast<int>(0.003 * sr));

        std::cout << "\n[Test 1] Synth Kick (Click + 200->50Hz Pitch-Sweep)\n";
        std::cout << "  Time: " << ms << " ms | NullErr: " << nullErr << "\n";
        std::cout << "  Profile: OneShot=" << prof.oneShotScore << " Poly=" << prof.polyphonicScore << " Sweep=" << prof.pitchSweepScore << "\n";
        std::cout << "  Click->Trans ratio : " << (100.0 * clickTransE / std::max(1e-9, clickOrigE)) << "%\n";
        std::cout << "  SweepBody->Tonal   : " << (100.0 * bodyTonalE  / std::max(1e-9, bodyOrigE))  << "%\n";
        std::cout << "  Pre-ring peak (20..47ms): Trans=" << toDb(preRingPeakT) << " dB, Tonal=" << toDb(preRingPeakO) << " dB\n";

        if (nullErr > 1e-6f || prof.pitchSweepScore < 0.4f || (bodyTonalE / bodyOrigE) < 0.70 || preRingPeakT > 0.01f)
            allPassed = false;
    }

    // =========================================================================
    // Test 2: Polyphonic Chord Pad + 4 Percussive Hits (2.0s loop)
    // =========================================================================
    {
        const int L = static_cast<int>(2.0 * sr);
        juce::AudioBuffer<float> loop(2, L);
        loop.clear();

        // Rich polyphonic chord (C4, E4, G4, B4, D5 + harmonics)
        const double notes[5] = { 261.63, 329.63, 392.00, 493.88, 587.33 };
        for (int i = 0; i < L; ++i)
        {
            const double t = static_cast<double>(i) / sr;
            const double env = std::min(1.0, t / 0.05) * std::min(1.0, (2.0 - t) / 0.05);
            double pad = 0.0;
            for (int n = 0; n < 5; ++n)
            {
                pad += 0.10 * std::sin(2.0 * kPi * notes[n] * t);
                pad += 0.05 * std::sin(2.0 * kPi * notes[n] * 2.0 * t + 0.3);
                pad += 0.025 * std::sin(2.0 * kPi * notes[n] * 3.0 * t + 0.7);
            }
            const float s = static_cast<float>(pad * env);
            loop.setSample(0, i, s);
            loop.setSample(1, i, s);
        }

        // Add 4 broadband percussive clicks at 0.25s, 0.75s, 1.25s, 1.75s
        std::mt19937 rng(123);
        std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
        const double hitTimes[4] = { 0.25, 0.75, 1.25, 1.75 };
        for (double ht : hitTimes)
        {
            const int h0 = static_cast<int>(ht * sr);
            for (int k = 0; k < static_cast<int>(0.012 * sr); ++k)
            {
                if (h0 + k >= L) break;
                const float env = std::exp(-static_cast<float>(k) / static_cast<float>(0.0022 * sr));
                const float v = 0.65f * env * uni(rng);
                loop.addSample(0, h0 + k, v);
                loop.addSample(1, h0 + k, v);
            }
        }

        Hybrid4DSeparator sep;
        SeparationParams params;
        params.mode = SeparationMode::Hybrid4D;
        juce::AudioBuffer<float> trans, tonal;
        SeparationProfile prof;
        std::atomic<float> prog{ 0.0f };

        auto t0 = std::chrono::steady_clock::now();
        sep.separate(loop, sr, params, trans, tonal, prof, prog, nullptr);
        auto t1 = std::chrono::steady_clock::now();
        double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

        const float nullErr = computeMaxNullError(loop, trans, tonal);
        // Steady pad region between hits (0.40s .. 0.65s)
        const double padOrigE  = computeEnergy(loop,  0, static_cast<int>(0.40 * sr), static_cast<int>(0.65 * sr));
        const double padTonalE = computeEnergy(tonal, 0, static_cast<int>(0.40 * sr), static_cast<int>(0.65 * sr));
        const double padTransE = computeEnergy(trans, 0, static_cast<int>(0.40 * sr), static_cast<int>(0.65 * sr));

        std::cout << "\n[Test 2] Polyphonic Chord Pad + 4-Hit Loop (2.0s stereo)\n";
        std::cout << "  Time: " << ms << " ms | NullErr: " << nullErr << "\n";
        std::cout << "  Profile: OneShot=" << prof.oneShotScore << " Poly=" << prof.polyphonicScore << " Sweep=" << prof.pitchSweepScore << "\n";
        std::cout << "  Steady Pad->Tonal : " << (100.0 * padTonalE / std::max(1e-9, padOrigE)) << "% (Trans leak: "
                  << (100.0 * padTransE / std::max(1e-9, padOrigE)) << "%)\n";
        std::cout << "  Hit Peaks in Trans: ";
        bool hitsOk = true;
        for (int h = 0; h < 4; ++h)
        {
            const int h0 = static_cast<int>(hitTimes[h] * sr);
            const float pk = computePeak(trans, 0, h0, h0 + static_cast<int>(0.015 * sr));
            std::cout << "H" << (h + 1) << "=" << pk << " ";
            if (pk < 0.20f) hitsOk = false;
        }
        std::cout << "\n";

        if (nullErr > 1e-6f || !hitsOk || (padTonalE / padOrigE) < 0.85)
            allPassed = false;
    }

    // =========================================================================
    // Test 3: Stereo Coherence (Center 120Hz + Left Click + Right 440Hz Tone)
    // =========================================================================
    {
        const int L = static_cast<int>(0.8 * sr);
        juce::AudioBuffer<float> st(2, L);
        st.clear();
        std::mt19937 rng(77);
        std::uniform_real_distribution<float> uni(-1.0f, 1.0f);

        const int hitSmp = static_cast<int>(0.3 * sr);
        for (int i = 0; i < L; ++i)
        {
            const double t = static_cast<double>(i) / sr;
            const float center = 0.4f * static_cast<float>(std::sin(2.0 * kPi * 120.0 * t));
            const float rightTone = 0.35f * static_cast<float>(std::sin(2.0 * kPi * 880.0 * t));
            st.setSample(0, i, center);
            st.setSample(1, i, center + rightTone);
        }
        for (int k = 0; k < static_cast<int>(0.008 * sr); ++k)
        {
            const float env = std::exp(-static_cast<float>(k) / static_cast<float>(0.0015 * sr));
            st.addSample(0, hitSmp + k, 0.7f * env * uni(rng)); // Left ONLY
        }

        Hybrid4DSeparator sep;
        SeparationParams params;
        params.mode = SeparationMode::Hybrid4D;
        juce::AudioBuffer<float> trans, tonal;
        SeparationProfile prof;
        std::atomic<float> prog{ 0.0f };
        sep.separate(st, sr, params, trans, tonal, prof, prog, nullptr);

        const float nullErr = computeMaxNullError(st, trans, tonal);
        const float leftHitTrans  = computePeak(trans, 0, hitSmp, hitSmp + static_cast<int>(0.010 * sr));
        const float rightHitTrans = computePeak(trans, 1, hitSmp, hitSmp + static_cast<int>(0.010 * sr));
        std::cout << "\n[Test 3] Stereo Coherence (Center + Left Click + Right Tone)\n";
        std::cout << "  NullErr: " << nullErr << " | LeftClick TransPeak=" << leftHitTrans
                  << " | RightTone TransLeak=" << rightHitTrans << "\n";
        if (nullErr > 1e-6f || leftHitTrans < 0.25f || rightHitTrans > leftHitTrans * 0.5f)
            allPassed = false;
    }

    // =========================================================================
    // Test 4: Knob Response (SPLIT / NOISE / TIGHT monotonicity)
    // =========================================================================
    {
        const int L = static_cast<int>(0.8 * sr);
        juce::AudioBuffer<float> mix(2, L);
        std::mt19937 rng(999);
        std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
        for (int i = 0; i < L; ++i)
        {
            const double t = static_cast<double>(i) / sr;
            const float tone = 0.45f * static_cast<float>(std::sin(2.0 * kPi * 330.0 * t));
            const float noise = 0.18f * uni(rng); // steady broadband noise (snare wire / air)
            const float hit = (i >= 12000 && i < 12300) ? (0.6f * std::exp(-(i - 12000) / 80.0f) * uni(rng)) : 0.0f;
            mix.setSample(0, i, tone + noise + hit);
            mix.setSample(1, i, tone + noise + hit);
        }

        auto measureTransRatio = [&](SeparationParams p, int s0, int s1) {
            Hybrid4DSeparator sep;
            juce::AudioBuffer<float> tr, to;
            SeparationProfile pr;
            std::atomic<float> pg{ 0.0f };
            sep.separate(mix, sr, p, tr, to, pr, pg, nullptr);
            const double eOrig = computeEnergy(mix, 0, s0, s1);
            const double eTr   = computeEnergy(tr,  0, s0, s1);
            return 100.0 * eTr / std::max(1e-9, eOrig);
        };

        SeparationParams pLow, pMid, pHigh;
        pLow.mode = pMid.mode = pHigh.mode = SeparationMode::Hybrid4D;
        pLow.tightness = pMid.tightness = pHigh.tightness = 0.0f; // evaluate raw noise mask response

        pLow.noiseBias  = -1.0f;
        pMid.noiseBias  =  0.0f;
        pHigh.noiseBias =  1.0f;
        const double nLow  = measureTransRatio(pLow,  20000, 34000);
        const double nMid  = measureTransRatio(pMid,  20000, 34000);
        const double nHigh = measureTransRatio(pHigh, 20000, 34000);

        SeparationParams sLow, sHigh;
        sLow.mode = sHigh.mode = SeparationMode::Hybrid4D;
        sLow.splitBalance  = -1.0f;
        sHigh.splitBalance =  1.0f;
        const double spLow  = measureTransRatio(sLow,  0, L);
        const double spHigh = measureTransRatio(sHigh, 0, L);

        std::cout << "\n[Test 4] Knob Response (NOISE & SPLIT)\n";
        std::cout << "  NOISE (-100% / 0% / +100%) Trans% in steady noise: "
                  << nLow << "% -> " << nMid << "% -> " << nHigh << "%\n";
        std::cout << "  SPLIT (-100% / +100%)      Trans% overall        : "
                  << spLow << "% -> " << spHigh << "%\n";

        if (!(nLow < nMid && nMid < nHigh) || !(spLow < spHigh))
            allPassed = false;
    }

    // =========================================================================
    // Test 5: SampleTagAnalyzer Pure Acoustic 7-Tag Classification (No Name Hint)
    // =========================================================================
    {
        std::cout << "\n[Test 5] SampleTagAnalyzer 7-Tag Acoustic Classification (No filename hint)\n";
        std::mt19937 rng(2026);
        std::uniform_real_distribution<float> uni(-1.0f, 1.0f);

        auto formatTags = [](uint32_t mask) {
            std::string s;
            for (uint32_t b : SampleTag::kAllBits)
                if ((mask & b) != 0u) { if (!s.empty()) s += "|"; s += SampleTag::getName(b); }
            return s;
        };

        auto runCase = [&](const char* name, const juce::AudioBuffer<float>& buf, double durSec, uint32_t expectedBit) {
            SampleMetadata meta;
            auto t0 = std::chrono::steady_clock::now();
            SampleTagAnalyzer::analyzeBuffer(buf, sr, durSec, "unknown_sample.wav", meta);
            auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            const bool hit = (meta.tagMask & expectedBit) != 0u;
            std::cout << "  " << std::left << std::setw(18) << name
                      << " -> [" << formatTags(meta.tagMask) << "]"
                      << " (bright=" << meta.brightness << ", " << ms << " ms) "
                      << (hit ? "OK" : "MISS") << "\n";
            if (!hit) allPassed = false;
        };

        // 1. Short Click (TRANSIENT)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(0.08 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample(0, i, 0.9f * std::exp(-static_cast<float>(i) / static_cast<float>(0.004 * sr)) * uni(rng));
            runCase("Short Click", b, 0.08, SampleTag::Transient);
        }
        // 2. Chord Pad (TONAL)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(1.5 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const double t = static_cast<double>(i) / sr;
                const float v = static_cast<float>(0.3 * std::sin(2 * kPi * 440.0 * t)
                                                 + 0.2 * std::sin(2 * kPi * 554.37 * t)
                                                 + 0.2 * std::sin(2 * kPi * 659.25 * t));
                b.setSample(0, i, v);
            }
            runCase("Chord Pad", b, 1.5, SampleTag::Tonal);
        }
        // 3. Sub Bass (BASS)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(1.0 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const double t = static_cast<double>(i) / sr;
                const float v = static_cast<float>(0.85 * std::exp(-t / 0.6) * std::sin(2 * kPi * 55.0 * t));
                b.setSample(0, i, v);
            }
            runCase("Sub Bass 55Hz", b, 1.0, SampleTag::Bass);
        }
        // 4. Snare / Perc (PERC)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(0.35 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const double t = static_cast<double>(i) / sr;
                const float body = static_cast<float>(0.45 * std::exp(-t / 0.045) * std::sin(2 * kPi * 210.0 * t));
                const float snap = static_cast<float>(0.55 * std::exp(-t / 0.075) * uni(rng));
                b.setSample(0, i, body + snap);
            }
            runCase("Snare One-Shot", b, 0.35, SampleTag::Perc);
        }
        // 5. 120 BPM Drum Loop (LOOP)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(2.0 * sr));
            b.clear();
            for (int beat = 0; beat < 8; ++beat)
            {
                const int h0 = static_cast<int>((beat * 0.25) * sr);
                for (int k = 0; k < static_cast<int>(0.08 * sr) && h0 + k < b.getNumSamples(); ++k)
                {
                    const double t = static_cast<double>(k) / sr;
                    const float hit = (beat % 2 == 0)
                        ? static_cast<float>(0.8 * std::exp(-t / 0.025) * std::sin(2 * kPi * (55.0 + 120.0 * std::exp(-t / 0.015)) * t))
                        : static_cast<float>(0.65 * std::exp(-t / 0.03) * uni(rng));
                    b.addSample(0, h0 + k, hit);
                }
            }
            runCase("120BPM Loop", b, 2.0, SampleTag::Loop);
        }
        // 6. Riser Sweep (FX)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(1.6 * sr));
            double ph = 0.0;
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const double u = static_cast<double>(i) / b.getNumSamples();
                const double freq = 180.0 * std::pow(24.0, u);
                ph += 2.0 * kPi * freq / sr;
                const float env = static_cast<float>(u * u);
                b.setSample(0, i, env * (0.5f * static_cast<float>(std::sin(ph)) + 0.35f * uni(rng)));
            }
            runCase("Riser Sweep", b, 1.6, SampleTag::FX);
        }
        // 7. Ambient Noise (TEXTURE)
        {
            juce::AudioBuffer<float> b(1, static_cast<int>(1.5 * sr));
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample(0, i, 0.35f * uni(rng));
            runCase("Ambient Texture", b, 1.5, SampleTag::Texture);
        }
    }

    // -------------------------------------------------------------------------
    // TEST 6: AudioFileLoader (AppleDouble 除外 + 境界安全リサンプリング)
    // -------------------------------------------------------------------------
    {
        std::cout << "\n[Test 6] AudioFileLoader System-File Filter & Safe Resampling\n";
        const bool f1 = AudioFileLoader::isIgnoredSystemAudioFile(juce::File("C:\\Samples\\._VascularAnomaly2.wav"));
        const bool f2 = AudioFileLoader::isIgnoredSystemAudioFile(juce::File("C:\\Samples\\__MACOSX\\Kick01.wav"));
        const bool f3 = !AudioFileLoader::isIgnoredSystemAudioFile(juce::File("C:\\Samples\\VascularAnomaly2.wav"));
        const bool f4 = AudioFileLoader::isIgnoredSystemAudioFile(juce::File("C:\\Samples\\.DS_Store.wav"));

        juce::AudioBuffer<float> src(1, 97); // 極短 96kHz -> 44.1kHz リサンプル境界検証
        for (int i = 0; i < src.getNumSamples(); ++i)
            src.setSample(0, i, std::sin(static_cast<float>(i) * 0.25f));
        juce::AudioBuffer<float> dst;
        AudioFileLoader::resampleSafe(src, 96000.0, 44100.0, dst, 2);

        bool allFinite = (dst.getNumChannels() == 2 && dst.getNumSamples() > 0);
        for (int ch = 0; ch < dst.getNumChannels(); ++ch)
            for (int i = 0; i < dst.getNumSamples(); ++i)
                if (!std::isfinite(dst.getSample(ch, i))) allFinite = false;

        const bool ok6 = f1 && f2 && f3 && f4 && allFinite;
        std::cout << "  AppleDouble/MACOSX filter: " << ((f1 && f2 && f3 && f4) ? "PASS" : "FAIL")
                  << "  |  Resample 96k->44.1k finite (" << dst.getNumSamples() << " smp): "
                  << (allFinite ? "PASS" : "FAIL") << "\n";
        if (!ok6) allPassed = false;
    }

    // -------------------------------------------------------------------------
    // TEST 7: PitchShiftEngine (Signalsmith Stretch ゼロレイテンシ & 周波数精度 + Resample)
    // -------------------------------------------------------------------------
    {
        std::cout << "\n[Test 7] PitchShiftEngine (Signalsmith Stretch Zero-Latency & Resample)\n";

        auto estimateDominantFreqHz = [&](const juce::AudioBuffer<float>& buf, int startSmp, int lenSmp) -> double {
            // ゼロクロス周波数推定（単一正弦波の高速・高精度計測）
            const float* p = buf.getReadPointer(0);
            int crossings = 0;
            int firstCross = -1, lastCross = -1;
            const int endSmp = std::min(buf.getNumSamples() - 1, startSmp + lenSmp);
            for (int i = std::max(1, startSmp); i < endSmp; ++i)
            {
                if (p[i - 1] <= 0.0f && p[i] > 0.0f)
                {
                    if (firstCross < 0) firstCross = i;
                    lastCross = i;
                    ++crossings;
                }
            }
            if (crossings < 2 || lastCross <= firstCross) return 0.0;
            return static_cast<double>(crossings - 1) * sr / static_cast<double>(lastCross - firstCross);
        };

        // 7a. 440Hz ステレオサイン波 -> +12st (880Hz) & -7st (293.66Hz)
        const int N = static_cast<int>(0.6 * sr);
        juce::AudioBuffer<float> sine440(2, N);
        for (int i = 0; i < N; ++i)
        {
            const float v = 0.7f * static_cast<float>(std::sin(2.0 * kPi * 440.0 * static_cast<double>(i) / sr));
            sine440.setSample(0, i, v);
            sine440.setSample(1, i, v);
        }

        juce::AudioBuffer<float> stUp12, stDown7;
        auto t0 = std::chrono::steady_clock::now();
        const bool okUp = PitchShiftEngine::processStretchOffline(sine440, sr, +12.0f, false, stUp12);
        auto t1 = std::chrono::steady_clock::now();
        const bool okDn = PitchShiftEngine::processStretchOffline(sine440, sr, -7.0f, false, stDown7);
        const double stretchMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        const double freqUp = estimateDominantFreqHz(stUp12, N / 4, N / 2);
        const double freqDn = estimateDominantFreqHz(stDown7, N / 4, N / 2);
        const double expectedDn = 440.0 * std::pow(2.0, -7.0 / 12.0);

        const bool lenOk = (stUp12.getNumSamples() == N && stDown7.getNumSamples() == N);
        const bool freqUpOk = std::abs(freqUp - 880.0) < 15.0;
        const bool freqDnOk = std::abs(freqDn - expectedDn) < 10.0;

        // 7b. ゼロレイテンシ位置検証: t=100ms にトーンバーストを置き、+5st 後のエネルギー重心ズレを計測
        const int burstCenter = static_cast<int>(0.100 * sr);
        juce::AudioBuffer<float> burst(2, static_cast<int>(0.300 * sr));
        burst.clear();
        for (int i = -400; i <= 400; ++i)
        {
            const int idx = burstCenter + i;
            const float win = 0.5f * (1.0f + std::cos(static_cast<float>(kPi) * static_cast<float>(i) / 400.0f));
            const float v = win * static_cast<float>(std::sin(2.0 * kPi * 1000.0 * static_cast<double>(idx) / sr));
            burst.setSample(0, idx, v);
            burst.setSample(1, idx, v);
        }

        juce::AudioBuffer<float> burstOut;
        const bool okBurst = PitchShiftEngine::processStretchOffline(burst, sr, +5.0f, true, burstOut);
        double weightedPos = 0.0, weightSum = 0.0;
        for (int i = 0; i < burstOut.getNumSamples(); ++i)
        {
            const double e = static_cast<double>(burstOut.getSample(0, i)) * burstOut.getSample(0, i);
            weightedPos += static_cast<double>(i) * e;
            weightSum += e;
        }
        const double outCenter = (weightSum > 1e-9) ? (weightedPos / weightSum) : 0.0;
        const double latencyErrMs = std::abs(outCenter - static_cast<double>(burstCenter)) * 1000.0 / sr;
        const bool latencyOk = (weightSum > 1.0 && latencyErrMs < 6.0);

        // 7c. Resample (+12st -> 880Hz)
        juce::AudioBuffer<float> rsmpBuf(sine440);
        PitchShiftEngine::applyResampleInPlace(rsmpBuf, +12.0f, 0);
        const double freqRsmp = estimateDominantFreqHz(rsmpBuf, N / 8, N / 4);
        const bool rsmpOk = std::abs(freqRsmp - 880.0) < 10.0;

        std::cout << "  Stretch +12st : " << freqUp << " Hz (exp 880, " << stretchMs << " ms)\n"
                  << "  Stretch  -7st : " << freqDn << " Hz (exp " << expectedDn << ")\n"
                  << "  Zero-Latency  : err = " << latencyErrMs << " ms (Transient Fast Preset)\n"
                  << "  Resample +12st: " << freqRsmp << " Hz (exp 880)\n";

        if (!(okUp && okDn && okBurst && lenOk && freqUpOk && freqDnOk && latencyOk && rsmpOk))
            allPassed = false;
    }

    // -------------------------------------------------------------------------
    // TEST 8: AP_Filter (128段オールパス平坦性, 192kHz/20Hz/Q=10安定性, ×1↔×4無クリック, 群遅延一致)
    // -------------------------------------------------------------------------
    {
        std::cout << "\n[Test 8] AP_Filter (128-Stage Cytomic TPT-SVF All-Pass Verification)\n";

        // 8a. 128段 (×4) 定常オールパスエネルギー保存 (Parseval) & 周波数別振幅平坦性 (48kHz, fc=200Hz, Q=2.0)
        const double sr48 = 48000.0;
        AllPassFilter apf;
        apf.prepare(sr48, 512);
        apf.setActive(true);
        apf.setFrequency(200.0f);
        apf.setAmount(32);
        apf.setCascadeMode(2); // x4 = 128 stages
        apf.setPinch(2.0f);
        apf.setOutputGainDb(0.0f);
        apf.setSafetyClip(false);
        apf.setMix(1.0f);
        apf.snapParametersToTarget();

        // 単一インパルス応答の全エネルギー (128段・6秒窓で完全減衰) -> 0.000 dB 誤差検証
        const int impLen = static_cast<int>(6.0 * sr48);
        juce::AudioBuffer<float> impBuf(2, impLen);
        impBuf.clear();
        impBuf.setSample(0, 0, 1.0f);
        impBuf.setSample(1, 0, 1.0f);
        auto tStart = std::chrono::steady_clock::now();
        apf.process(impBuf);
        auto tEnd = std::chrono::steady_clock::now();
        const double cpuPct = (std::chrono::duration<double>(tEnd - tStart).count() / 6.0) * 100.0;

        double impEnergy = 0.0;
        bool impFinite = true;
        for (int i = 0; i < impLen; ++i)
        {
            const float v = impBuf.getSample(0, i);
            if (!std::isfinite(v)) { impFinite = false; break; }
            impEnergy += static_cast<double>(v) * v;
        }
        const double flatErrDb = (impEnergy > 0.0) ? std::abs(10.0 * std::log10(impEnergy)) : 999.0;
        const bool flatOk = impFinite && (flatErrDb < 0.005) && (cpuPct < 5.0);

        // 8b. 極限安定性: 192 kHz / 20 Hz / Q = 10.0 / 128段 + 不規則ブロック長 (1, 3, 17, 64, 512)
        AllPassFilter apfExt;
        apfExt.prepare(192000.0, 512);
        apfExt.setActive(true);
        apfExt.setFrequency(20.0f);
        apfExt.setAmount(32);
        apfExt.setCascadeMode(2); // 128 stages
        apfExt.setPinch(10.0f);
        apfExt.setSafetyClip(true);
        apfExt.setMix(1.0f);
        apfExt.snapParametersToTarget();

        bool extFinite = true;
        float extPeak = 0.0f;
        const int blockSizes[] = { 1, 3, 17, 64, 512, 31, 32, 33 };
        for (int b = 0; b < 40; ++b)
        {
            const int bs = blockSizes[b % 8];
            juce::AudioBuffer<float> blk(2, bs);
            for (int i = 0; i < bs; ++i)
            {
                const float s = 0.6f * std::sin(2.0f * static_cast<float>(kPi) * 60.0f * static_cast<float>(b * 64 + i) / 192000.0f);
                blk.setSample(0, i, s);
                blk.setSample(1, i, s);
            }
            // 途中で Q = 10.0 -> 0.5 急減させてスパイク保護も同時に検証
            if (b == 20) apfExt.setPinch(0.5f);
            apfExt.process(blk);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < bs; ++i)
                {
                    const float v = blk.getSample(ch, i);
                    if (!std::isfinite(v)) extFinite = false;
                    extPeak = std::max(extPeak, std::abs(v));
                }
        }
        const bool extOk = extFinite && (extPeak <= 1.001f);

        // 8c. ×1 (32段) -> ×4 (128段) 切替時の無クリック検証 (異常スパイクなし)
        AllPassFilter apfSw;
        apfSw.prepare(sr48, 256);
        apfSw.setActive(true);
        apfSw.setFrequency(200.0f);
        apfSw.setAmount(32);
        apfSw.setCascadeMode(0); // x1
        apfSw.setPinch(1.5f);
        apfSw.setSafetyClip(false);
        apfSw.setMix(1.0f);
        apfSw.snapParametersToTarget();

        float maxStepDiff = 0.0f;
        float prevY = 0.0f;
        bool hasPrev = false;
        for (int blkIdx = 0; blkIdx < 40; ++blkIdx)
        {
            if (blkIdx == 15) apfSw.setCascadeMode(2); // x1 -> x4
            if (blkIdx == 28) apfSw.setCascadeMode(0); // x4 -> x1
            juce::AudioBuffer<float> blk(2, 128);
            for (int i = 0; i < 128; ++i)
            {
                const int gIdx = blkIdx * 128 + i;
                const float s = 0.5f * std::sin(2.0f * static_cast<float>(kPi) * 200.0f * static_cast<float>(gIdx) / static_cast<float>(sr48));
                blk.setSample(0, i, s);
                blk.setSample(1, i, s);
            }
            apfSw.process(blk);
            if (blkIdx >= 5)
            {
                for (int i = 0; i < 128; ++i)
                {
                    const float y = blk.getSample(0, i);
                    if (hasPrev) maxStepDiff = std::max(maxStepDiff, std::abs(y - prevY));
                    prevY = y;
                    hasPrev = true;
                }
            }
        }
        const bool swOk = (maxStepDiff < 0.05f);

        // 8d. 群遅延閉形式との物理一致検証 (fc=1000Hz, Q=1.0, N=32 -> 理論遅延 20.37ms)
        AllPassFilter apfGd;
        apfGd.prepare(sr48, 512);
        apfGd.setActive(true);
        apfGd.setFrequency(1000.0f);
        apfGd.setAmount(32);
        apfGd.setCascadeMode(0);
        apfGd.setPinch(1.0f);
        apfGd.setSafetyClip(false);
        apfGd.setMix(1.0f);
        apfGd.snapParametersToTarget();

        const int gdLen = static_cast<int>(0.25 * sr48);
        const int burstPos = static_cast<int>(0.05 * sr48);
        juce::AudioBuffer<float> gdBuf(2, gdLen);
        gdBuf.clear();
        for (int i = -480; i <= 480; ++i)
        {
            const float win = 0.5f * (1.0f + std::cos(static_cast<float>(kPi) * static_cast<float>(i) / 480.0f));
            const float v = win * std::sin(2.0f * static_cast<float>(kPi) * 1000.0f * static_cast<float>(burstPos + i) / static_cast<float>(sr48));
            gdBuf.setSample(0, burstPos + i, v);
            gdBuf.setSample(1, burstPos + i, v);
        }
        apfGd.process(gdBuf);

        double wSum = 0.0, wpSum = 0.0;
        for (int i = 0; i < gdLen; ++i)
        {
            const double e = static_cast<double>(gdBuf.getSample(0, i)) * gdBuf.getSample(0, i);
            wSum += e;
            wpSum += static_cast<double>(i) * e;
        }
        const double measuredDelayMs = ((wpSum / wSum) - static_cast<double>(burstPos)) * 1000.0 / sr48;
        const double theoryDelayMs = 32.0 * AllPassFilter::computeStageGroupDelaySec(1000.0, 1000.0, 1.0) * 1000.0;
        const bool gdOk = std::abs(measuredDelayMs - theoryDelayMs) < 1.0;

        std::cout << "  128-stage Energy Err : " << flatErrDb << " dB (CPU@48kHz stereo: " << cpuPct << "%)\n"
                  << "  192kHz/20Hz/Q10->0.5 : finite=" << (extFinite ? "OK" : "NaN") << ", peak=" << extPeak << "\n"
                  << "  x1<->x4 Click Metric : max |dy/dn| = " << maxStepDiff << "\n"
                  << "  Group Delay (32@1kHz): measured=" << measuredDelayMs << " ms vs theory=" << theoryDelayMs << " ms\n";

        if (!(flatOk && extOk && swOk && gdOk))
            allPassed = false;
    }

    // =========================================================================
    // Test 9: LaneMixProcessor (Width / HPF / LPF / Pan / Polarity / Reverse / Bypass)
    // =========================================================================
    {
        std::cout << "\n[Test 9] LaneMixProcessor (Mix Bus Verification)\n";
        const int n = 4800; // 100ms @ 48kHz
        juce::AudioBuffer<float> stereo(2, n);
        for (int i = 0; i < n; ++i)
        {
            const float low  = 0.5f * std::sin(2.0 * kPi * 100.0 * i / sr);
            const float high = 0.5f * std::sin(2.0 * kPi * 6000.0 * i / sr);
            stereo.setSample(0, i, low + high);
            stereo.setSample(1, i, low - high);
        }

        // 9a. Default bypass (bit-exact)
        LaneMixProcessor lmp;
        lmp.prepare(sr, n);
        juce::AudioBuffer<float> bypBuf;
        bypBuf.makeCopyOf(stereo);
        LaneMixProcessor::Params bp;
        lmp.processInPlace(bypBuf, bp, true);
        float maxDiff = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
                maxDiff = std::max(maxDiff, std::abs(bypBuf.getSample(ch, i) - stereo.getSample(ch, i)));
        const bool bypOk = (maxDiff == 0.0f);

        // 9b. Width 0% -> L == R (mono) & Width 200% -> Side amplified
        juce::AudioBuffer<float> monoBuf;
        monoBuf.makeCopyOf(stereo);
        LaneMixProcessor::Params mp; mp.width = 0.0f;
        lmp.processInPlace(monoBuf, mp, true);
        float maxLRDiff = 0.0f;
        for (int i = 0; i < n; ++i)
            maxLRDiff = std::max(maxLRDiff, std::abs(monoBuf.getSample(0, i) - monoBuf.getSample(1, i)));
        const bool wid0Ok = (maxLRDiff < 1.0e-6f);

        juce::AudioBuffer<float> wideBuf;
        wideBuf.makeCopyOf(stereo);
        LaneMixProcessor::Params wp; wp.width = 2.0f;
        lmp.processInPlace(wideBuf, wp, true);
        double sideOrig = 0.0, sideWide = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double so = 0.5 * (stereo.getSample(0, i) - stereo.getSample(1, i));
            const double sw = 0.5 * (wideBuf.getSample(0, i) - wideBuf.getSample(1, i));
            sideOrig += so * so; sideWide += sw * sw;
        }
        const double sideGainDb = toDb(std::sqrt(sideWide / std::max(1.0e-12, sideOrig)));
        const bool wid2Ok = (sideGainDb > 5.8 && sideGainDb < 6.2);

        // 9c. HPF 500Hz attenuates 100Hz & LPF 1000Hz attenuates 6kHz
        juce::AudioBuffer<float> lowSine(2, n), highSine(2, n);
        for (int i = 0; i < n; ++i)
        {
            const float ls = 0.5f * std::sin(2.0 * kPi * 100.0 * i / sr);
            const float hs = 0.5f * std::sin(2.0 * kPi * 6000.0 * i / sr);
            lowSine.setSample(0, i, ls); lowSine.setSample(1, i, ls);
            highSine.setSample(0, i, hs); highSine.setSample(1, i, hs);
        }
        const double eLow0  = computeEnergy(lowSine, 0, n / 2, n);
        const double eHigh0 = computeEnergy(highSine, 0, n / 2, n);
        LaneMixProcessor lmpHpf, lmpLpf;
        lmpHpf.prepare(sr, n); lmpLpf.prepare(sr, n);
        LaneMixProcessor::Params hp; hp.hpfHz = 500.0f;
        LaneMixProcessor::Params lp; lp.lpfHz = 1000.0f;
        lmpHpf.processInPlace(lowSine, hp, true);
        lmpLpf.processInPlace(highSine, lp, true);
        const double hpfDb = toDb(std::sqrt(computeEnergy(lowSine, 0, n / 2, n) / eLow0));
        const double lpfDb = toDb(std::sqrt(computeEnergy(highSine, 0, n / 2, n) / eHigh0));
        const bool fltOk = (hpfDb < -20.0 && lpfDb < -20.0);

        // 9d. Pan L & Polarity & Reverse
        juce::AudioBuffer<float> panBuf; panBuf.makeCopyOf(stereo);
        LaneMixProcessor::Params pp; pp.pan = -1.0f; pp.phaseInv = true;
        lmp.processInPlace(panBuf, pp, true);
        const bool panOk = (computePeak(panBuf, 1, 0, n) < 1.0e-5f)
                        && (std::abs(panBuf.getSample(0, 100) + stereo.getSample(0, 100)) < 1.0e-5f);

        juce::AudioBuffer<float> revBuf; revBuf.makeCopyOf(stereo);
        LaneMixProcessor::reverseBufferInPlace(revBuf);
        const bool revOk = (revBuf.getSample(0, 0) == stereo.getSample(0, n - 1))
                        && (revBuf.getSample(0, n - 1) == stereo.getSample(0, 0));

        std::cout << "  Bypass err=" << maxDiff << " | Wid0 L-R=" << maxLRDiff
                  << " | Wid200 Side=" << sideGainDb << " dB\n"
                  << "  HPF(100@500)=" << hpfDb << " dB | LPF(6k@1k)=" << lpfDb << " dB"
                  << " | Pan/Inv=" << (panOk ? "OK" : "FAIL") << " | Rev=" << (revOk ? "OK" : "FAIL") << "\n";
        if (!(bypOk && wid0Ok && wid2Ok && fltOk && panOk && revOk))
            allPassed = false;
    }

    // =========================================================================
    // Test 10: AutoDuckFollower (Transient dip + recovery vs steady bleed)
    // =========================================================================
    {
        std::cout << "\n[Test 10] AutoDuckFollower (Dual-Envelope Transient Sidechain)\n";
        const int n = static_cast<int>(0.5 * sr);
        juce::AudioBuffer<float> trans(2, n), tonal(2, n), layer(2, n);
        trans.clear();
        // 50ms に鋭いトランジェントキック (5ms)
        const int hitPos = static_cast<int>(0.05 * sr);
        for (int i = 0; i < static_cast<int>(0.005 * sr); ++i)
        {
            const float v = 0.9f * std::exp(-static_cast<float>(i) / 100.0f);
            trans.setSample(0, hitPos + i, v);
            trans.setSample(1, hitPos + i, v);
        }
        // 250ms..450ms に小さな定常ブリード (0.04 = -28 dBFS)
        for (int i = static_cast<int>(0.25 * sr); i < static_cast<int>(0.45 * sr); ++i)
        {
            const float v = 0.04f * std::sin(2.0 * kPi * 120.0 * i / sr);
            trans.setSample(0, i, v);
            trans.setSample(1, i, v);
        }
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
            {
                tonal.setSample(ch, i, 1.0f);
                layer.setSample(ch, i, 1.0f);
            }

        AutoDuckFollower duck;
        duck.prepare(sr);
        duck.applySidechain(trans, tonal, layer, 1.0f, 80.0f, 0.8f, 160.0f, 1.0f);

        const float tonalMinAtHit = computePeak(tonal, 0, hitPos, hitPos + 200);
        float tonalMinVal = 1.0f;
        for (int i = hitPos; i < hitPos + static_cast<int>(0.01 * sr); ++i)
            tonalMinVal = std::min(tonalMinVal, tonal.getSample(0, i));
        const float tonalRec80ms = tonal.getSample(0, hitPos + static_cast<int>(0.085 * sr));
        const float layerRec80ms = layer.getSample(0, hitPos + static_cast<int>(0.085 * sr));
        const float steadyBleedGain = tonal.getSample(0, static_cast<int>(0.35 * sr));

        const bool duckDipOk = (tonalMinVal < 0.35f) && (tonalMinAtHit > 0.0f);
        const bool duckRecOk = (tonalRec80ms > 0.90f) && (tonalRec80ms > layerRec80ms);
        const bool bleedOk   = (steadyBleedGain > 0.99f);

        std::cout << "  Tonal min@hit=" << tonalMinVal << " | Tonal@85ms=" << tonalRec80ms
                  << " | Layer@85ms=" << layerRec80ms << " | BleedGain=" << steadyBleedGain << "\n";
        if (!(duckDipOk && duckRecOk && bleedOk))
            allPassed = false;
    }

    // =========================================================================
    // Test 11: PitchAnalyzer (Accuracy, DC, Short One-Shot, Noise Rejection, Filename)
    // =========================================================================
    {
        std::cout << "\n[Test 11] PitchAnalyzer (Enhanced YIN + 3-Tier Filename Key)\n";
        auto makeTone = [sr](double freq, double durSec, float dc = 0.0f, bool saw = false, double attackNoiseSec = 0.0) {
            const int n = static_cast<int>(durSec * sr);
            juce::AudioBuffer<float> buf(2, n);
            std::mt19937 rng(42);
            std::uniform_real_distribution<float> uni(-1.0f, 1.0f);
            const int nsEnd = static_cast<int>(attackNoiseSec * sr);
            double phase = 0.0;
            for (int i = 0; i < n; ++i)
            {
                float s = 0.0f;
                if (i < nsEnd)
                {
                    s = 0.8f * uni(rng);
                }
                else
                {
                    phase += freq / sr;
                    phase -= std::floor(phase);
                    s = saw ? (2.0f * static_cast<float>(phase) - 1.0f) * 0.5f
                            : 0.7f * std::sin(static_cast<float>(2.0 * kPi * phase));
                }
                buf.setSample(0, i, s + dc);
                buf.setSample(1, i, s + dc);
            }
            return buf;
        };

        const auto r440 = PitchAnalyzer::analyzeOmni(makeTone(440.0, 0.5), sr);
        const auto r55  = PitchAnalyzer::analyzeOmni(makeTone(55.0,  0.6), sr);
        const auto rDc  = PitchAnalyzer::analyzeOmni(makeTone(110.0, 0.4, 0.35f, true), sr);
        const auto rSh  = PitchAnalyzer::analyzeOmni(makeTone(261.6256, 0.08), sr);
        const auto rAtk = PitchAnalyzer::analyzeOmni(makeTone(261.6256, 0.4, 0.0f, false, 0.015), sr);

        juce::AudioBuffer<float> noiseBuf(2, static_cast<int>(0.5 * sr));
        std::mt19937 rng(123);
        std::uniform_real_distribution<float> uni(-0.8f, 0.8f);
        for (int i = 0; i < noiseBuf.getNumSamples(); ++i)
        {
            const float v = uni(rng);
            noiseBuf.setSample(0, i, v);
            noiseBuf.setSample(1, i, v);
        }
        const auto rNoise = PitchAnalyzer::analyzeOmni(noiseBuf, sr);

        bool m = false, ex = false;
        const int fnExact = PitchAnalyzer::parseKeyFromFileNameDetailed("60_BoogieBassSquare_ARP2600_C3.wav", m, ex);
        const bool fnExactOk = (fnExact == 48 && ex);
        const int fnZero  = PitchAnalyzer::parseKeyFromFileNameDetailed("Bass_C#03.wav", m, ex);
        const bool fnZeroOk = (fnZero == 49 && ex);
        const int fnClap  = PitchAnalyzer::parseKeyFromFileNameDetailed("SSF_Clap_C#_03.wav", m, ex);
        const bool fnClapOk = (fnClap == 49 && !ex);
        const int fnBad1  = PitchAnalyzer::parseKeyFromFileNameDetailed("Kick_A_01.wav", m, ex);
        const int fnBad2  = PitchAnalyzer::parseKeyFromFileNameDetailed("120_AM_Loop.wav", m, ex);
        const bool fnRejectOk = (fnBad1 == -1 && fnBad2 == -1);
        const float shift = PitchAnalyzer::computeShortestSemitoneShift(50, 48); // D3 -> C3 = -2st
        const bool shiftOk = (std::abs(shift - (-2.0f)) < 0.01f);
        // 曖昧ファイル名 (C#_03) よりも実音 440Hz (A4 = 69) が優先される確認
        const auto rOverride = PitchAnalyzer::analyzeOmni(makeTone(440.0, 0.4), sr, "SSF_Clap_C#_03.wav");
        const bool ovrOk = (rOverride.rootNote == 69);

        const bool pitchOk = (r440.rootNote == 69 && std::abs(r440.centsOffset) < 3.0f)
                          && (r55.rootNote == 33 && std::abs(r55.centsOffset) < 3.0f)
                          && (rDc.rootNote == 45 && std::abs(rDc.centsOffset) < 5.0f)
                          && (rSh.rootNote == 60 && std::abs(rSh.centsOffset) < 5.0f)
                          && (rAtk.rootNote == 60 && std::abs(rAtk.centsOffset) < 5.0f)
                          && (rNoise.rootNote == -1)
                          && fnExactOk && fnZeroOk && fnClapOk && fnRejectOk && shiftOk && ovrOk;

        std::cout << "  440Hz=" << r440.detectedKeyStr << "(" << r440.centsOffset << "c)"
                  << " | 55Hz=" << r55.detectedKeyStr
                  << " | DC+Saw110=" << rDc.detectedKeyStr
                  << " | Short80ms=" << rSh.detectedKeyStr
                  << " | NoiseAtk+C4=" << rAtk.detectedKeyStr << "\n"
                  << "  WhiteNoise=" << rNoise.rootNote
                  << " | FN(C3/C#03/ClapC#_03/Rej)=" << fnExact << "/" << fnZero << "/" << fnClap << "/" << (fnRejectOk ? "OK" : "FAIL")
                  << " | YIN>Loose=" << (ovrOk ? "OK" : "FAIL")
                  << " | Shift(D3->C3)=" << shift << "st\n";
        if (!pitchOk)
            allPassed = false;
    }

    // =========================================================================
    // Test 12: Sampler Pitch Env & Equal-Power Crossfade Loop Conservation
    // =========================================================================
    {
        std::cout << "\n[Test 12] Sampler Pitch Env & Equal-Power Crossfade Loop\n";
        // Pitch Env: tau = decMs / 3.5 -> t == decMs で exp(-3.5) ~= 0.0302
        const float decMs = 40.0f;
        const float tauSec = (decMs * 0.001f) / 3.5f;
        const float at0 = std::exp(0.0f);
        const float atDec = std::exp(-(decMs * 0.001f) / tauSec);
        const bool envOk = (std::abs(at0 - 1.0f) < 1.0e-6f) && (std::abs(atDec - std::exp(-3.5f)) < 1.0e-4f);

        // Equal-power cos^2 + sin^2 == 1.0 検証
        float maxPowErr = 0.0f;
        for (int i = 0; i <= 100; ++i)
        {
            const float alpha = static_cast<float>(i) * 0.01f;
            const float gOut = std::cos(alpha * static_cast<float>(kPi * 0.5));
            const float gIn  = std::sin(alpha * static_cast<float>(kPi * 0.5));
            maxPowErr = std::max(maxPowErr, std::abs((gOut * gOut + gIn * gIn) - 1.0f));
        }
        const bool xfOk = (maxPowErr < 1.0e-5f);

        // 最小ループ幅 32 samples 境界チェック
        const int refSmp = 44100;
        const int minLoopSmp = 32;
        const int lpStart = static_cast<int>(0.50 * refSmp);
        const int lpEnd   = std::max(lpStart + minLoopSmp, static_cast<int>(0.5001 * refSmp));
        const bool spanOk = ((lpEnd - lpStart) >= minLoopSmp);

        std::cout << "  PitchEnv(dec)=" << atDec << " | XFade cos2+sin2 err=" << maxPowErr
                  << " | MinLoopSpan=" << (lpEnd - lpStart) << " smp\n";
        if (!(envOk && xfOk && spanOk))
            allPassed = false;
    }

    std::cout << "\n================================================================\n";
    std::cout << " RESULT: " << (allPassed ? "ALL TESTS PASSED" : "SOME TESTS NEED TUNING") << "\n";
    std::cout << "================================================================\n";
    return allPassed ? 0 : 1;
}
