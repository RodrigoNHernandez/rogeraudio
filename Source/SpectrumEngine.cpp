#include "SpectrumEngine.h"

#include <algorithm>
#include <cmath>

SpectrumEngine::SpectrumEngine() : fft (fftOrder)
{
    window.resize ((size_t) fftSize);
    double sum = 0.0;
    for (int i = 0; i < fftSize; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / (fftSize - 1));
        window[(size_t) i] = (float) w;
        sum += w;
    }
    ampScale = (float) (2.0 / sum); // a full-scale sine reads 0 dBFS

    timeBuf.assign ((size_t) fftSize, 0.0f);
    fftBuf.assign ((size_t) fftSize * 2, 0.0f);
    powMain.assign ((size_t) numBins, 0.0f);
    powSide.assign ((size_t) numBins, 0.0f);
    prefix.assign ((size_t) numBins + 1, 0.0f);

    for (int i = 0; i < numPoints; ++i)
        freqs[(size_t) i] = minFreq * std::pow (maxFreq / minFreq, (float) i / (float) (numPoints - 1));

    newMain.fill (floorDb);
    newSide.fill (floorDb);
    curveMain.fill (floorDb);
    curveSide.fill (floorDb);
    severity.fill (0.0f);

    prepare (48000.0);
}

void SpectrumEngine::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    rebuildMap();
}

void SpectrumEngine::setParams (float slopeDbPerOct, float smoothingOctaves, float sensitivityDb, float fallDbPerSec)
{
    slope = slopeDbPerOct;
    sens = sensitivityDb;
    fall = fallDbPerSec;

    if (std::abs (smoothingOctaves - smoothOct) > 1.0e-6f)
    {
        smoothOct = smoothingOctaves;
        rebuildMap();
    }
}

void SpectrumEngine::rebuildMap()
{
    const float binHz = (float) (sampleRate / (double) fftSize);

    for (int i = 0; i < numPoints; ++i)
    {
        auto& m = pmap[(size_t) i];
        m = PointMap {};
        const float f = freqs[(size_t) i];

        if (f > 0.49f * (float) sampleRate)
            continue; // above what this sample rate can show

        m.valid = true;
        m.pos = f / binHz;

        if (smoothOct > 0.0f)
        {
            const float lo = f * std::pow (2.0f, -0.5f * smoothOct);
            const float hi = f * std::pow (2.0f, 0.5f * smoothOct);
            const int i0 = std::max (1, (int) std::ceil (lo / binHz));
            const int i1 = std::min (numBins - 1, (int) std::floor (hi / binHz));

            if (i1 > i0)
            {
                m.i0 = i0;
                m.i1 = i1;
                m.interp = false;
            }
        }
    }
}

void SpectrumEngine::analyse (const SampleRing& ring, std::vector<float>& power)
{
    ring.latest (timeBuf.data(), fftSize);

    for (int i = 0; i < fftSize; ++i)
        fftBuf[(size_t) i] = timeBuf[(size_t) i] * window[(size_t) i];

    std::fill (fftBuf.begin() + fftSize, fftBuf.end(), 0.0f);
    fft.performFrequencyOnlyForwardTransform (fftBuf.data());

    for (int k = 0; k < numBins; ++k)
    {
        const float m = fftBuf[(size_t) k] * ampScale;
        power[(size_t) k] = m * m;
    }
}

void SpectrumEngine::toDisplay (const std::vector<float>& power, std::array<float, numPoints>& out)
{
    prefix[0] = 0.0f;
    for (int k = 0; k < numBins; ++k)
        prefix[(size_t) k + 1] = prefix[(size_t) k] + power[(size_t) k];

    for (int i = 0; i < numPoints; ++i)
    {
        const auto& m = pmap[(size_t) i];

        if (! m.valid)
        {
            out[(size_t) i] = floorDb;
            continue;
        }

        const float f = freqs[(size_t) i];
        float db;

        if (m.interp)
        {
            // Catmull-Rom interpolation between FFT bins, in dB: rounder curve than linear
            const int k = (int) m.pos;
            const float t = m.pos - (float) k;
            auto bin = [&power] (int idx)
            {
                return 10.0f * std::log10 (power[(size_t) juce::jlimit (0, numBins - 1, idx)] + 1.0e-15f);
            };
            const float p0 = bin (k - 1), p1 = bin (k), p2 = bin (k + 1), p3 = bin (k + 2);
            db = 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t
                         + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
        }
        else
        {
            const float p = (prefix[(size_t) m.i1 + 1] - prefix[(size_t) m.i0]) / (float) (m.i1 - m.i0 + 1);
            db = 10.0f * std::log10 (p + 1.0e-15f);
        }

        db += slope * std::log2 (f / 1000.0f);
        out[(size_t) i] = std::max (db, floorDb);
    }
}

void SpectrumEngine::process (const SampleRing& mainRing, const SampleRing& sideRing, float dtSeconds)
{
    const float dt = juce::jlimit (0.001f, 0.25f, dtSeconds);

    analyse (mainRing, powMain);
    analyse (sideRing, powSide);
    toDisplay (powMain, newMain);
    toDisplay (powSide, newSide);

    // Ballistics: instant attack, constant dB/s release
    for (int i = 0; i < numPoints; ++i)
    {
        auto ballistic = [this, dt] (float& current, float target)
        {
            if (target >= current)
                current = target;
            else
                current = std::max (target, current - fall * dt);
        };

        ballistic (curveMain[(size_t) i], newMain[(size_t) i]);
        ballistic (curveSide[(size_t) i], newSide[(size_t) i]);
    }

    computeSeverity (dt);
    findZones();
}

void SpectrumEngine::computeSeverity (float dt)
{
    float peakA = floorDb, peakB = floorDb;
    for (int i = 0; i < numPoints; ++i)
    {
        peakA = std::max (peakA, curveMain[(size_t) i]);
        peakB = std::max (peakB, curveSide[(size_t) i]);
    }

    // Reference = the quieter of the two tracks' own peaks. A collision is
    // critical when BOTH tracks are loud at the same frequency.
    const float ref = std::min (peakA, peakB);
    const bool active = ref > -75.0f;

    const float kUp = 1.0f - std::exp (-dt / 0.08f);
    const float kDown = 1.0f - std::exp (-dt / 1.0f);

    for (int i = 0; i < numPoints; ++i)
    {
        float inst = 0.0f;

        if (active)
        {
            const float a = curveMain[(size_t) i];
            const float b = curveSide[(size_t) i];
            const float level = std::min (a, b);
            float s = juce::jlimit (0.0f, 1.0f, (level - (ref - sens)) / sens);
            s *= s; // emphasise the really loud overlaps
            const float closeness = 1.0f - 0.5f * juce::jlimit (0.0f, 1.0f, std::abs (a - b) / 18.0f);
            inst = s * closeness;
        }

        float& p = severity[(size_t) i];
        p += (inst - p) * (inst > p ? kUp : kDown);
    }
}

void SpectrumEngine::findZones()
{
    zones.clear();

    constexpr float threshold = 0.30f;
    constexpr int maxGap = 12;
    int i = 0;

    while (i < numPoints)
    {
        if (severity[(size_t) i] < threshold)
        {
            ++i;
            continue;
        }

        const int start = i;
        int last = i, gap = 0;

        for (int j = i; j < numPoints; ++j)
        {
            if (severity[(size_t) j] >= threshold)
            {
                last = j;
                gap = 0;
            }
            else if (++gap > maxGap)
            {
                break;
            }
        }

        i = last + 1;

        if (last - start < 6)
            continue;

        Zone z;
        z.fLo = freqs[(size_t) start];
        z.fHi = freqs[(size_t) last];

        for (int j = start; j <= last; ++j)
        {
            const float s = severity[(size_t) j];
            z.score += s * s;
            if (s > z.peak)
            {
                z.peak = s;
                z.fPeak = freqs[(size_t) j];
            }
        }

        z.level = z.peak >= 0.70f ? 2 : (z.peak >= 0.50f ? 1 : 0);
        zones.push_back (z);
    }

    std::sort (zones.begin(), zones.end(), [] (const Zone& a, const Zone& b) { return a.score > b.score; });

    if (zones.size() > 5)
        zones.resize (5);
}
