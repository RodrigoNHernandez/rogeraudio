#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

//==============================================================================
// Lock-free single-producer ring buffer. The audio thread pushes mono samples,
// the UI thread takes snapshots of the latest N samples.
class SampleRing
{
public:
    static constexpr int size = 1 << 16;

    void push (const float* x, int n) noexcept
    {
        auto w = writePos.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
            data[(size_t) ((w + (uint64_t) i) & mask)] = x[i];
        writePos.store (w + (uint64_t) n, std::memory_order_release);
    }

    void latest (float* dst, int n) const noexcept
    {
        const auto w = writePos.load (std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            dst[i] = data[(size_t) ((w - (uint64_t) n + (uint64_t) i) & mask)];
    }

private:
    static constexpr uint64_t mask = (uint64_t) size - 1;
    std::array<float, (size_t) size> data {};
    std::atomic<uint64_t> writePos { 0 };
};

//==============================================================================
// Computes two log-spaced spectra (this track / sidechain track) and a
// per-frequency "collision severity" in [0, 1].
class SpectrumEngine
{
public:
    static constexpr int fftOrder = 13;
    static constexpr int fftSize = 1 << fftOrder;
    static constexpr int numBins = fftSize / 2 + 1;
    static constexpr int numPoints = 1800;      // display points, 20 Hz .. 20 kHz (600 per decade)
    static constexpr float minFreq = 20.0f;
    static constexpr float maxFreq = 20000.0f;
    static constexpr float floorDb = -150.0f;

    struct Zone
    {
        float fLo = 0, fHi = 0, fPeak = 0, peak = 0, score = 0;
        int level = 0; // 0 = leve, 1 = moderada, 2 = critica
    };

    SpectrumEngine();

    void prepare (double newSampleRate);
    void setParams (float slopeDbPerOct, float smoothingOctaves, float sensitivityDb, float fallDbPerSec);
    void process (const SampleRing& mainRing, const SampleRing& sideRing, float dtSeconds);

    const std::array<float, numPoints>& getMainCurve() const noexcept { return curveMain; }
    const std::array<float, numPoints>& getSideCurve() const noexcept { return curveSide; }
    const std::array<float, numPoints>& getSeverity() const noexcept { return severity; }
    const std::vector<Zone>& getZones() const noexcept { return zones; }
    float getFrequency (int i) const noexcept { return freqs[(size_t) i]; }

private:
    struct PointMap
    {
        bool valid = false;
        bool interp = true;
        int i0 = 0, i1 = 0;
        float pos = 0.0f;
    };

    void rebuildMap();
    void analyse (const SampleRing& ring, std::vector<float>& power);
    void toDisplay (const std::vector<float>& power, std::array<float, numPoints>& out);
    void computeSeverity (float dt);
    void findZones();

    juce::dsp::FFT fft;
    std::vector<float> window, timeBuf, fftBuf, powMain, powSide, prefix;
    std::array<float, numPoints> freqs {}, newMain {}, newSide {}, curveMain {}, curveSide {}, severity {};
    std::array<PointMap, numPoints> pmap {};
    std::vector<Zone> zones;

    double sampleRate = 48000.0;
    float slope = 4.5f, smoothOct = 1.0f / 6.0f, sens = 30.0f, fall = 20.0f, ampScale = 1.0f;
};
