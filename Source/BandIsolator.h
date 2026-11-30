#pragma once

#include <juce_dsp/juce_dsp.h>
#include <cmath>

// Steep band-pass used to "solo" a frequency region: three cascaded state-variable
// band-pass stages (about 36 dB/oct on each side), unity gain at the centre.
class BandIsolator
{
public:
    static constexpr int stages = 3;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        juce::dsp::ProcessSpec spec { newSampleRate, 512u, 1u };

        for (auto& f : filters)
        {
            f.prepare (spec);
            f.setType (juce::dsp::StateVariableTPTFilterType::bandpass);
        }

        reset();
    }

    void reset()
    {
        for (auto& f : filters)
            f.reset();
    }

    void setBand (float centreHz, float bandwidthOctaves)
    {
        const float maxFreq = 0.45f * (float) sampleRate;
        const float fc = juce::jlimit (20.0f, maxFreq, centreHz);

        // total Q of the whole cascade for the requested bandwidth
        const float p = std::pow (2.0f, juce::jmax (0.05f, bandwidthOctaves));
        const float totalQ = std::sqrt (p) / (p - 1.0f);

        // n cascaded 2nd-order band-passes narrow the bandwidth by sqrt(2^(1/n) - 1)
        stageQ = totalQ * std::sqrt (std::pow (2.0f, 1.0f / (float) stages) - 1.0f);

        for (auto& f : filters)
        {
            f.setCutoffFrequency (fc);
            f.setResonance (stageQ);
        }
    }

    float process (float x)
    {
        // an unnormalised SVF band-pass peaks at gain Q, so divide each stage by Q
        for (auto& f : filters)
            x = f.processSample (0, x) / stageQ;

        return x;
    }

private:
    std::array<juce::dsp::StateVariableTPTFilter<float>, (size_t) stages> filters;
    double sampleRate = 48000.0;
    float stageQ = 1.0f;
};
