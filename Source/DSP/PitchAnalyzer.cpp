// ==========================================
// File: PitchAnalyzer.cpp
// PicoSampler 移植: 高精度 YIN ピッチ解析 ＆ ファイル名キー検出実装
// ==========================================
#include "PitchAnalyzer.h"
#include <cmath>
#include <regex>
#include <algorithm>
#include <cctype>

PitchAnalyzer::AnalysisResult PitchAnalyzer::analyzeOmni(const juce::AudioBuffer<float>& buffer,
                                                         double sampleRate,
                                                         const juce::String& fileName)
{
    AnalysisResult res;
    if (buffer.getNumSamples() < 128 || sampleRate <= 0.0) return res;

    bool isMinor = false;
    const int fileKey = parseKeyFromFileName(fileName, isMinor);

    const int numSamples = buffer.getNumSamples();
    const int numCh = buffer.getNumChannels();
    // 長大な音源を安全にキャップ (最大 8 秒まで解析して応答を高速化)
    const int capSamples = std::min(numSamples, static_cast<int>(sampleRate * 8.0));
    std::vector<float> mono(static_cast<size_t>(capSamples), 0.0f);
    const float invCh = 1.0f / static_cast<float>(std::max(1, numCh));
    for (int ch = 0; ch < numCh; ++ch)
    {
        const float* r = buffer.getReadPointer(ch);
        for (int i = 0; i < capSamples; ++i)
            mono[static_cast<size_t>(i)] += r[i] * invCh;
    }

    std::vector<float> detectedPitches;
    std::vector<float> detectedCentsList;

    const int frameSize = static_cast<int>(std::min(static_cast<double>(capSamples), sampleRate * 0.15));
    const int hopSize   = std::max(128, frameSize / 2);
    const int startOff  = static_cast<int>(capSamples * 0.05);

    for (int pos = startOff; pos + frameSize <= capSamples; pos += hopSize)
    {
        float rms = 0.0f;
        for (int i = 0; i < frameSize; ++i)
        {
            const float s = mono[static_cast<size_t>(pos + i)];
            rms += s * s;
        }
        rms = std::sqrt(rms / static_cast<float>(std::max(1, frameSize)));
        if (rms < 0.015f) continue;

        float c = 0.0f;
        const float hz = analyzePitchYin(mono.data() + pos, frameSize, sampleRate, 25.0f, 2000.0f);
        if (hz > 0.0f)
        {
            detectedPitches.push_back(hz);
            hzToMidiNote(hz, c);
            detectedCentsList.push_back(c);
        }
    }

    float detectedHz = 0.0f;
    float dspCents = 0.0f;
    if (!detectedPitches.empty())
    {
        std::sort(detectedPitches.begin(), detectedPitches.end());
        detectedHz = detectedPitches[detectedPitches.size() / 2];

        std::sort(detectedCentsList.begin(), detectedCentsList.end());
        dspCents = detectedCentsList[detectedCentsList.size() / 2];
    }
    else
    {
        detectedHz = analyzePitchYin(mono.data(), capSamples, sampleRate, 25.0f, 2000.0f);
    }

    const int dspKey = (detectedHz > 0.0f) ? static_cast<int>(std::round(hzToMidiNote(detectedHz, dspCents))) : -1;

    if (fileKey >= 0)
    {
        res.rootNote = juce::jlimit(0, 127, fileKey);
        res.centsOffset = dspCents;
        res.confidence = 0.98f;
        res.detectedKeyStr = juce::MidiMessage::getMidiNoteName(res.rootNote, true, true, 4);
        res.isMinor = isMinor;
        return res;
    }

    if (dspKey >= 0)
    {
        res.rootNote = juce::jlimit(0, 127, dspKey);
        res.centsOffset = dspCents;
        res.confidence = 0.85f;
        res.detectedKeyStr = juce::MidiMessage::getMidiNoteName(res.rootNote, true, true, 4);
        return res;
    }

    return res;
}

float PitchAnalyzer::analyzePitchYin(const float* samples, int numSamples, double sampleRate, float minFreq, float maxFreq)
{
    if (samples == nullptr || numSamples < 64 || sampleRate <= 0.0) return 0.0f;

    const int maxLag = static_cast<int>(sampleRate / std::max(10.0f, minFreq));
    const int minLag = static_cast<int>(sampleRate / std::min(static_cast<float>(sampleRate) * 0.45f, maxFreq));
    if (maxLag <= minLag || numSamples <= maxLag + minLag) return 0.0f;

    std::vector<float> d(static_cast<size_t>(maxLag), 0.0f);
    const int W = numSamples - maxLag;
    for (int t = 1; t < maxLag; ++t)
    {
        float sum = 0.0f;
        for (int i = 0; i < W; ++i)
        {
            const float delta = samples[i] - samples[i + t];
            sum += delta * delta;
        }
        d[static_cast<size_t>(t)] = sum;
    }

    std::vector<float> dPrime(static_cast<size_t>(maxLag), 1.0f);
    float runningSum = 0.0f;
    for (int t = 1; t < maxLag; ++t)
    {
        runningSum += d[static_cast<size_t>(t)];
        dPrime[static_cast<size_t>(t)] = (runningSum > 1.0e-6f) ? (d[static_cast<size_t>(t)] * static_cast<float>(t)) / runningSum : 1.0f;
    }

    constexpr float kThreshold = 0.15f;
    int tau = -1;
    for (int t = minLag; t < maxLag; ++t)
    {
        if (dPrime[static_cast<size_t>(t)] < kThreshold)
        {
            while (t + 1 < maxLag && dPrime[static_cast<size_t>(t + 1)] < dPrime[static_cast<size_t>(t)])
                ++t;
            tau = t;
            break;
        }
    }

    if (tau < 0)
    {
        float minVal = 1.0f;
        for (int t = minLag; t < maxLag; ++t)
        {
            if (dPrime[static_cast<size_t>(t)] < minVal)
            {
                minVal = dPrime[static_cast<size_t>(t)];
                tau = t;
            }
        }
        if (minVal > 0.40f) return 0.0f;
    }

    if (tau <= 0) return 0.0f;

    float betterTau = static_cast<float>(tau);
    if (tau > minLag && tau < maxLag - 1)
    {
        const float s0 = dPrime[static_cast<size_t>(tau - 1)];
        const float s1 = dPrime[static_cast<size_t>(tau)];
        const float s2 = dPrime[static_cast<size_t>(tau + 1)];
        const float denom = 2.0f * (s2 - 2.0f * s1 + s0);
        if (std::abs(denom) > 1.0e-6f)
            betterTau += (s0 - s2) / denom;
    }

    return static_cast<float>(sampleRate / betterTau);
}

int PitchAnalyzer::parseKeyFromFileName(const juce::String& fileName, bool& outIsMinor)
{
    outIsMinor = false;
    if (fileName.isEmpty()) return -1;

    const std::string str = fileName.toStdString();
    static const std::regex octKeyRegex(
        R"((?:^|[\s_\-\(\)\[\]])([A-G][#b]?)(?:_|\-|\s)?(-?\d)(m|maj|min|minor|major)?(?:_|\-|\s|\.|\)|$))",
        std::regex::icase);
    std::smatch match;
    if (std::regex_search(str, match, octKeyRegex))
    {
        std::string noteName = match[1].str();
        const int octave = std::stoi(match[2].str());
        std::string scaleType = match[3].str();

        if (!noteName.empty()) noteName[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(noteName[0])));
        if (noteName.length() >= 2 && (noteName[1] == 'b' || noteName[1] == 'B'))
        {
            switch (noteName[0])
            {
                case 'D': noteName = "C#"; break;
                case 'E': noteName = "D#"; break;
                case 'G': noteName = "F#"; break;
                case 'A': noteName = "G#"; break;
                case 'B': noteName = "A#"; break;
                default: break;
            }
        }

        static const char* const kNotes[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        for (int i = 0; i < 12; ++i)
        {
            if (noteName == kNotes[i])
            {
                std::transform(scaleType.begin(), scaleType.end(), scaleType.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (scaleType == "m" || scaleType == "min" || scaleType == "minor")
                    outIsMinor = true;
                return (octave + 1) * 12 + i;
            }
        }
    }
    return -1;
}

float PitchAnalyzer::hzToMidiNote(float hz, float& outCents) noexcept
{
    if (hz <= 0.0f) { outCents = 0.0f; return 60.0f; }
    const float note = 69.0f + 12.0f * std::log2(hz / 440.0f);
    const float rounded = std::round(note);
    outCents = (note - rounded) * 100.0f;
    return note;
}
