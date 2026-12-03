#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

//==============================================================================
// Lock-free single-producer ring buffer. The audio thread pushes mono samples,
// the analysis thread takes snapshots of the latest N samples.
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

    // total number of samples pushed so far (lets the analysis know if new audio arrived)
    uint64_t position() const noexcept { return writePos.load (std::memory_order_acquire); }

private:
    static constexpr uint64_t mask = (uint64_t) size - 1;
    std::array<float, (size_t) size> data {};
    std::atomic<uint64_t> writePos { 0 };
};

//==============================================================================
// Computes two log-spaced spectra (this track / sidechain track), a per-frequency
// collision severity in [0, 1], a long-term average of both, the ranked overlap
// zones (with which track dominates each one) and the main spectral peaks.
class SpectrumEngine
{
public:
    static constexpr int fftOrder = 13;
    static constexpr int fftSize = 1 << fftOrder;
    static constexpr int numBins = fftSize / 2 + 1;
    static constexpr int hiOrder = 15;                 // long FFT used only for peak frequencies
    static constexpr int hiSize = 1 << hiOrder;
    static constexpr int hiBins = hiSize / 2 + 1;
    static constexpr int numPoints = 1800;             // display points, 20 Hz .. 20 kHz (600 per decade)
    static constexpr float minFreq = 20.0f;
    static constexpr float maxFreq = 20000.0f;
    static constexpr float floorDb = -150.0f;

    using Curve = std::array<float, numPoints>;

    struct Zone
    {
        float fLo = 0, fHi = 0, fPeak = 0, peak = 0, score = 0;
        float diffDb = 0;  // mean level of this track minus the sidechain track in the zone
        int level = 0;     // 0 = mild, 1 = moderate, 2 = critical
    };

    struct Peak
    {
        float freq = 0, db = 0;
    };

    // Everything the editor needs, copied under a lock so the analysis can run on its own thread.
    struct Snapshot
    {
        Curve main {}, side {}, severity {};
        Curve avgMain {}, avgSide {}, avgSeverity {};
        Curve frozenMain {}, frozenSide {};
        bool hasFrozen = false, frozenWasAverage = false;
        std::vector<Zone> zonesLive, zonesAvg;
        std::vector<Peak> peaksLiveMain, peaksLiveSide, peaksAvgMain, peaksAvgSide;
        float avgSeconds = 0.0f;
        int avgFrames = 0;
        Curve mixAvg {};            // average of this track alone (used by the reference comparison)
        int mixAvgFrames = 0;
        float mixAvgSeconds = 0.0f;
    };

    SpectrumEngine();

    // Hann window and its amplitude scale (a full-scale sine reads 0 dBFS)
    static float makeHann (std::vector<float>& w, int n);

    // Maps an FFT power spectrum (fftSize bins) to the display curve: 1/N-octave smoothing, dB, tilt
    static void powerToCurve (const std::vector<float>& power, double sampleRate, float smoothOct, float slope, Curve& out);

    void prepare (double newSampleRate);
    void setParams (float slopeDbPerOct, float smoothingOctaves, float sensitivityDb, float fallDbPerSec);
    void process (const SampleRing& mainRing, const SampleRing& sideRing, float dtSeconds);

    void resetAverage();
    void notifySignalChanged(); // e.g. Mid/Side switched: old averages no longer apply
    void freeze (bool useAverage);
    void clearFreeze();
    bool hasFreeze() const noexcept { return hasFrozen; }
    void fillSnapshot (Snapshot& out) const;

    // live results (used by the tests)
    const std::vector<Zone>& getZones() const noexcept { return zonesLive; }
    const std::vector<Peak>& getPeaksMain() const noexcept { return peaksLiveMain; }
    const std::vector<Peak>& getPeaksSide() const noexcept { return peaksLiveSide; }
    float getFrequency (int i) const noexcept { return freqs[(size_t) i]; }

private:
    void analyse (const SampleRing& ring, std::vector<float>& power);
    void toDisplay (const std::vector<float>& power, Curve& out);
    void instantSeverity (const Curve& a, const Curve& b, Curve& out) const;
    void findZones (const Curve& sev, const Curve& a, const Curve& b, std::vector<Zone>& out) const;
    void accumulateAverage (float dt);
    void accumulateMainOnly (float dt);
    void computeAverage();
    void processHiRes (const SampleRing& mainRing, const SampleRing& sideRing, bool bothActive);
    void analyseHi (const SampleRing& ring, std::vector<float>& power);
    void findPeaks (const std::vector<float>& power, std::vector<Peak>& out);

    juce::dsp::FFT fft, fftHi;
    std::vector<float> window, timeBuf, fftBuf, powMain, powSide;
    std::vector<float> hiWindow, hiTime, hiBuf, hiTmpMain, hiTmpSide, hiSmoothMain, hiSmoothSide, hiTmp, hiDb;
    std::vector<double> hiSumMain, hiSumSide, hiPrefix;
    Curve freqs {}, newMain {}, newSide {}, curveMain {}, curveSide {}, severity {}, instSev {};
    Curve avgMain {}, avgSide {}, avgSeverity {}, frozenMain {}, frozenSide {};
    std::array<double, numPoints> sumMain {}, sumSide {};
    std::array<double, numPoints> sumMainOnly {};
    Curve mixAvg {};
    int mixAvgFrames = 0;
    float mixAvgSeconds = 0.0f;
    std::vector<Zone> zonesLive, zonesAvg;
    std::vector<Peak> peaksLiveMain, peaksLiveSide, peaksAvgMain, peaksAvgSide;

    double sampleRate = 48000.0;
    float slope = 4.5f, smoothOct = 1.0f / 6.0f, sens = 30.0f, fall = 20.0f, ampScale = 1.0f, hiAmpScale = 1.0f;
    int avgFrames = 0, hiFrames = 0, hiCounter = 0;
    float avgSeconds = 0.0f;
    bool hasFrozen = false, frozenWasAverage = false, hiInitialised = false;
};
