#include "ReferenceData.h"
#include "LoudnessMeter.h"
#include "SpectrumEngine.h"

#include <cmath>

namespace ReferenceAnalyzer
{
bool analyseFile (const juce::File& file, ReferenceData& out, std::atomic<float>& progress,
                  const std::function<bool()>& shouldCancel, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "This file could not be opened (use WAV, AIFF or FLAC).";
        return false;
    }

    const double sr = reader->sampleRate;
    const juce::int64 total = reader->lengthInSamples;
    const int nch = (int) reader->numChannels;

    if (sr < 8000.0 || total < (juce::int64) (2.0 * sr))
    {
        error = "The file is too short (it needs at least 2 seconds).";
        return false;
    }

    constexpr int blockSize = 16384;
    juce::AudioBuffer<float> buf (2, blockSize);

    auto readBlock = [&] (juce::int64 pos, int n)
    {
        buf.clear();
        reader->read (&buf, 0, n, pos, true, nch > 1);
        if (nch == 1)
            buf.copyFrom (1, 0, buf, 0, 0, n); // mono file: play it on both channels (dual mono)
    };

    // ---- pass 1: integrated loudness and its relative gate
    LoudnessMeter meter;
    meter.prepare (sr);

    for (juce::int64 pos = 0; pos < total; pos += blockSize)
    {
        if (shouldCancel())
        {
            error = "Cancelled.";
            return false;
        }

        const int n = (int) juce::jmin ((juce::int64) blockSize, total - pos);
        readBlock (pos, n);
        meter.process (buf.getReadPointer (0), buf.getReadPointer (1), n);
        progress.store (0.5f * (float) pos / (float) total);
    }

    const float lufs = meter.getIntegrated();
    const double gate = meter.getRelativeGate();
    if (lufs < -119.0f || gate < -119.0)
    {
        error = "The file is silent.";
        return false;
    }

    // ---- pass 2: average spectrum of the blocks above the gate
    constexpr int N = SpectrumEngine::fftSize;
    constexpr int hop = N / 2;
    constexpr int bins = SpectrumEngine::numBins;

    std::vector<float> window;
    const float ampScale = SpectrumEngine::makeHann (window, N);
    juce::dsp::FFT fft (SpectrumEngine::fftOrder);

    LoudnessMeter gateMeter;
    gateMeter.prepare (sr);

    std::vector<float> midRing ((size_t) N, 0.0f), sideRing ((size_t) N, 0.0f), fftData ((size_t) N * 2, 0.0f);
    std::vector<double> sumMid ((size_t) bins, 0.0), sumSide ((size_t) bins, 0.0);
    int writeIdx = 0, sinceFrame = 0;
    juce::int64 filled = 0, frames = 0;

    auto addFrame = [&] (const std::vector<float>& ringBuf, std::vector<double>& sum)
    {
        for (int i = 0; i < N; ++i)
            fftData[(size_t) i] = ringBuf[(size_t) ((writeIdx + i) % N)] * window[(size_t) i];

        std::fill (fftData.begin() + N, fftData.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (fftData.data());

        for (int k = 0; k < bins; ++k)
        {
            const double m = (double) fftData[(size_t) k] * (double) ampScale;
            sum[(size_t) k] += m * m;
        }
    };

    for (juce::int64 pos = 0; pos < total; pos += blockSize)
    {
        if (shouldCancel())
        {
            error = "Cancelled.";
            return false;
        }

        const int n = (int) juce::jmin ((juce::int64) blockSize, total - pos);
        readBlock (pos, n);

        const float* l = buf.getReadPointer (0);
        const float* r = buf.getReadPointer (1);

        for (int i = 0; i < n; ++i)
        {
            gateMeter.process (l + i, r + i, 1);

            midRing[(size_t) writeIdx] = 0.5f * (l[i] + r[i]);
            sideRing[(size_t) writeIdx] = 0.5f * (l[i] - r[i]);
            writeIdx = (writeIdx + 1) % N;
            ++filled;

            if (++sinceFrame >= hop && filled >= N)
            {
                sinceFrame = 0;

                if ((double) gateMeter.getMomentary() >= gate)
                {
                    addFrame (midRing, sumMid);
                    addFrame (sideRing, sumSide);
                    ++frames;
                }
            }
        }

        progress.store (0.5f + 0.5f * (float) pos / (float) total);
    }

    if (frames == 0)
    {
        error = "No part of the file is loud enough to analyse.";
        return false;
    }

    out.powMid.assign ((size_t) bins, 0.0f);
    out.powSide.assign ((size_t) bins, 0.0f);
    for (int k = 0; k < bins; ++k)
    {
        out.powMid[(size_t) k] = (float) (sumMid[(size_t) k] / (double) frames);
        out.powSide[(size_t) k] = (float) (sumSide[(size_t) k] / (double) frames);
    }

    out.valid = true;
    out.name = file.getFileName();
    out.sampleRate = sr;
    out.lufs = lufs;
    out.durationSeconds = (float) ((double) total / sr);
    progress.store (1.0f);
    return true;
}

juce::String encodePower (const std::vector<float>& power)
{
    juce::MemoryBlock mb (power.size() * 2);
    auto* bytes = static_cast<juce::uint8*> (mb.getData());

    for (size_t k = 0; k < power.size(); ++k)
    {
        const float db = juce::jlimit (-250.0f, 100.0f, 10.0f * std::log10 (power[k] + 1.0e-25f));
        const int q = (int) std::lround (db * 100.0f);
        const juce::uint16 u = (juce::uint16) (q & 0xffff);
        bytes[k * 2] = (juce::uint8) (u & 0xff);
        bytes[k * 2 + 1] = (juce::uint8) (u >> 8);
    }

    return juce::Base64::toBase64 (mb.getData(), mb.getSize());
}

std::vector<float> decodePower (const juce::String& text)
{
    juce::MemoryOutputStream mo;
    std::vector<float> power;

    if (! juce::Base64::convertFromBase64 (mo, text))
        return power;

    const auto* bytes = static_cast<const juce::uint8*> (mo.getData());
    const size_t n = mo.getDataSize() / 2;
    power.resize (n);

    for (size_t k = 0; k < n; ++k)
    {
        const auto u = (juce::uint16) (bytes[k * 2] | (bytes[k * 2 + 1] << 8));
        const int q = (int) (juce::int16) u;
        power[k] = std::pow (10.0f, (float) q / 1000.0f);
    }

    return power;
}
} // namespace ReferenceAnalyzer
