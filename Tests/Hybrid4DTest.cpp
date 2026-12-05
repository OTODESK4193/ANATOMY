#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include "../Source/DSP/HpssSeparator.h"
#include "../Source/DSP/Hybrid4DSeparator.h"
#include "../Source/DSP/SampleTagAnalyzer.h"
#include "../Source/DSP/AudioFileLoader.h"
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

    std::cout << "\n================================================================\n";
    std::cout << " RESULT: " << (allPassed ? "ALL TESTS PASSED" : "SOME TESTS NEED TUNING") << "\n";
    std::cout << "================================================================\n";
    return allPassed ? 0 : 1;
}
