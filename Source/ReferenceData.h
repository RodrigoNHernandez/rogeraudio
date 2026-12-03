#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <atomic>
#include <functional>
#include <vector>

// Average spectrum and loudness of a reference track.
struct ReferenceData
{
    bool valid = false;
    juce::String name;
    double sampleRate = 48000.0;
    float lufs = -120.0f;          // integrated loudness (BS.1770)
    float durationSeconds = 0.0f;
    std::vector<float> powMid, powSide; // average power per FFT bin, same scale as SpectrumEngine
};

namespace ReferenceAnalyzer
{
    // Reads an audio file (WAV, AIFF, FLAC, OGG, plus whatever the system decodes) and measures its integrated
    // loudness and its average Mid and Side spectra. Only the parts above the relative loudness gate are averaged.
    // progress goes from 0 to 1. Returns false (with a message) if the file cannot be used.
    bool analyseFile (const juce::File& file, ReferenceData& out, std::atomic<float>& progress,
                      const std::function<bool()>& shouldCancel, juce::String& error);

    // For saving in the plugin state: power spectra stored as 16-bit dB values in a text string
    juce::String encodePower (const std::vector<float>& power);
    std::vector<float> decodePower (const juce::String& text);
}
