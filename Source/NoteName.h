#pragma once

#include <juce_core/juce_core.h>
#include <cmath>

// "G2 +12c": nearest note (A4 = 440 Hz) and the deviation in cents.
inline juce::String noteLabel (float freqHz)
{
    if (freqHz <= 0.0f)
        return {};

    static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

    const float midi = 69.0f + 12.0f * std::log2 (freqHz / 440.0f);
    const int note = (int) std::round (midi);
    const int cents = (int) std::round ((midi - (float) note) * 100.0f);
    const int idx = ((note % 12) + 12) % 12;
    const int octave = (int) std::floor ((float) note / 12.0f) - 1;

    return juce::String (names[idx]) + juce::String (octave) + " " + (cents >= 0 ? "+" : "") + juce::String (cents) + "c";
}
