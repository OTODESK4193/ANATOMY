// ==========================================
// File: PitchAnalyzer.h
// PicoSampler 移植: 高精度 YIN ピッチ解析 ＆ ファイル名キー検出
// ==========================================
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <vector>

class PitchAnalyzer
{
public:
    struct AnalysisResult
    {
        int rootNote = -1;          // 検出MIDIノート (0-127), 不明は -1
        float centsOffset = 0.0f;   // セント偏位 (-50 ~ +50)
        float confidence = 0.0f;    // 信頼度 (0-1)
        juce::String detectedKeyStr = "Unknown";
        bool isMinor = false;
    };

    static AnalysisResult analyzeOmni(const juce::AudioBuffer<float>& buffer,
                                      double sampleRate,
                                      const juce::String& fileName = "");

    static float analyzePitchYin(const float* samples, int numSamples, double sampleRate,
                                 float minFreq = 20.0f, float maxFreq = 1200.0f);

    static float analyzePitchYinDetailed(const float* samples, int numSamples, double sampleRate,
                                         float minFreq, float maxFreq, float& outClarity);

    static int parseKeyFromFileName(const juce::String& fileName, bool& outIsMinor);
    static int parseKeyFromFileNameDetailed(const juce::String& fileName, bool& outIsMinor, bool& outHasExplicitOctave);

    // 2つの MIDI ノート間の最短半音シフト (-12 .. +12 にオクターブ畳み込み)
    static float computeShortestSemitoneShift(int srcNote, int targetNote, float srcCents = 0.0f, float targetCents = 0.0f) noexcept
    {
        float diff = static_cast<float>(targetNote - srcNote) + ((targetCents - srcCents) * 0.01f);
        while (diff > 12.0f)  diff -= 12.0f;
        while (diff < -12.0f) diff += 12.0f;
        while (diff > 6.0f)   diff -= 12.0f;
        while (diff < -6.0f)  diff += 12.0f;
        return juce::jlimit(-12.0f, 12.0f, diff);
    }

private:
    static float hzToMidiNote(float hz, float& outCents) noexcept;
};
