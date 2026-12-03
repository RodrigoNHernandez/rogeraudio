#include "SpectrumEngine.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr float activityGateDb = -75.0f; // both tracks must be above this to count as "sounding"

float dbToPower (float db) { return std::exp (db * 0.23025851f); }
} // namespace

float SpectrumEngine::makeHann (std::vector<float>& w, int n)
{
    w.resize ((size_t) n);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double v = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / (n - 1));
        w[(size_t) i] = (float) v;
        sum += v;
    }
    return (float) (2.0 / sum);
}

SpectrumEngine::SpectrumEngine() : fft (fftOrder), fftHi (hiOrder)
{
    ampScale = makeHann (window, fftSize);
    hiAmpScale = makeHann (hiWindow, hiSize);

    timeBuf.assign ((size_t) fftSize, 0.0f);
    fftBuf.assign ((size_t) fftSize * 2, 0.0f);
    powMain.assign ((size_t) numBins, 0.0f);
    powSide.assign ((size_t) numBins, 0.0f);

    hiTime.assign ((size_t) hiSize, 0.0f);
    hiBuf.assign ((size_t) hiSize * 2, 0.0f);
    hiTmpMain.assign ((size_t) hiBins, 0.0f);
    hiTmpSide.assign ((size_t) hiBins, 0.0f);
    hiSmoothMain.assign ((size_t) hiBins, 0.0f);
    hiSmoothSide.assign ((size_t) hiBins, 0.0f);
    hiTmp.assign ((size_t) hiBins, 0.0f);
    hiDb.assign ((size_t) hiBins, 0.0f);
    hiSumMain.assign ((size_t) hiBins, 0.0);
    hiSumSide.assign ((size_t) hiBins, 0.0);
    hiPrefix.assign ((size_t) hiBins + 1, 0.0);

    for (int i = 0; i < numPoints; ++i)
        freqs[(size_t) i] = minFreq * std::pow (maxFreq / minFreq, (float) i / (float) (numPoints - 1));

    newMain.fill (floorDb);
    newSide.fill (floorDb);
    curveMain.fill (floorDb);
    curveSide.fill (floorDb);
    avgMain.fill (floorDb);
    avgSide.fill (floorDb);
    frozenMain.fill (floorDb);
    frozenSide.fill (floorDb);
    severity.fill (0.0f);
    instSev.fill (0.0f);
    avgSeverity.fill (0.0f);
    mixAvg.fill (floorDb);

    prepare (48000.0);
}

void SpectrumEngine::prepare (double newSampleRate)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    resetAverage();
}

void SpectrumEngine::setParams (float slopeDbPerOct, float smoothingOctaves, float sensitivityDb, float fallDbPerSec)
{
    slope = slopeDbPerOct;
    sens = sensitivityDb;
    fall = fallDbPerSec;

    smoothOct = smoothingOctaves;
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

void SpectrumEngine::toDisplay (const std::vector<float>& power, Curve& out)
{
    powerToCurve (power, sampleRate, smoothOct, slope, out);
}

void SpectrumEngine::powerToCurve (const std::vector<float>& power, double sr, float smoothOct, float slope, Curve& out)
{
    const int bins = (int) power.size();
    const float binHz = (float) (sr / (double) fftSize);

    std::vector<double> prefix ((size_t) bins + 1, 0.0);
    for (int k = 0; k < bins; ++k)
        prefix[(size_t) k + 1] = prefix[(size_t) k] + (double) power[(size_t) k];

    for (int i = 0; i < numPoints; ++i)
    {
        const float f = minFreq * std::pow (maxFreq / minFreq, (float) i / (float) (numPoints - 1));

        if (f > 0.49f * (float) sr)
        {
            out[(size_t) i] = floorDb; // above what this sample rate can show
            continue;
        }

        const float pos = f / binHz;
        bool interp = true;
        int i0 = 0, i1 = 0;

        if (smoothOct > 0.0f)
        {
            const float lo = f * std::pow (2.0f, -0.5f * smoothOct);
            const float hi = f * std::pow (2.0f, 0.5f * smoothOct);
            i0 = std::max (1, (int) std::ceil (lo / binHz));
            i1 = std::min (bins - 1, (int) std::floor (hi / binHz));
            interp = ! (i1 > i0);
        }

        float db;
        if (interp)
        {
            // Catmull-Rom interpolation between FFT bins, in dB: rounder curve than linear
            const int k = (int) pos;
            const float t = pos - (float) k;
            auto bin = [&power, bins] (int idx)
            {
                return 10.0f * std::log10 (power[(size_t) juce::jlimit (0, bins - 1, idx)] + 1.0e-15f);
            };
            const float p0 = bin (k - 1), p1 = bin (k), p2 = bin (k + 1), p3 = bin (k + 2);
            db = 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t
                         + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
        }
        else
        {
            const float p = (float) ((prefix[(size_t) i1 + 1] - prefix[(size_t) i0]) / (double) (i1 - i0 + 1));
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

    // Live severity: instant value, then a fast-rise / ~1 s fall time average
    instantSeverity (curveMain, curveSide, instSev);
    const float kUp = 1.0f - std::exp (-dt / 0.08f);
    const float kDown = 1.0f - std::exp (-dt / 1.0f);
    for (int i = 0; i < numPoints; ++i)
    {
        float& p = severity[(size_t) i];
        const float inst = instSev[(size_t) i];
        p += (inst - p) * (inst > p ? kUp : kDown);
    }
    findZones (severity, curveMain, curveSide, zonesLive);

    // Long-term average: only counts the moments when BOTH tracks are sounding
    float peakA = floorDb, peakB = floorDb;
    for (int i = 0; i < numPoints; ++i)
    {
        peakA = std::max (peakA, newMain[(size_t) i]);
        peakB = std::max (peakB, newSide[(size_t) i]);
    }
    const bool bothActive = std::min (peakA, peakB) > activityGateDb;

    if (bothActive)
        accumulateAverage (dt);

    if (peakA > activityGateDb)
        accumulateMainOnly (dt);

    // Peak frequencies use a longer FFT, so they are computed less often
    if (++hiCounter >= 5)
    {
        hiCounter = 0;
        processHiRes (mainRing, sideRing, bothActive);
    }
}

void SpectrumEngine::instantSeverity (const Curve& a, const Curve& b, Curve& out) const
{
    float peakA = floorDb, peakB = floorDb;
    for (int i = 0; i < numPoints; ++i)
    {
        peakA = std::max (peakA, a[(size_t) i]);
        peakB = std::max (peakB, b[(size_t) i]);
    }

    // Reference = the quieter of the two tracks' own peaks. A collision is
    // critical when BOTH tracks are loud at the same frequency.
    const float ref = std::min (peakA, peakB);

    if (ref <= activityGateDb)
    {
        out.fill (0.0f);
        return;
    }

    for (int i = 0; i < numPoints; ++i)
    {
        const float x = a[(size_t) i];
        const float y = b[(size_t) i];
        const float level = std::min (x, y);
        float s = juce::jlimit (0.0f, 1.0f, (level - (ref - sens)) / sens);
        s *= s; // emphasise the really loud overlaps
        const float closeness = 1.0f - 0.5f * juce::jlimit (0.0f, 1.0f, std::abs (x - y) / 18.0f);
        out[(size_t) i] = s * closeness;
    }
}

void SpectrumEngine::findZones (const Curve& sev, const Curve& a, const Curve& b, std::vector<Zone>& out) const
{
    out.clear();

    constexpr float threshold = 0.30f;
    constexpr int maxGap = 12;
    int i = 0;

    while (i < numPoints)
    {
        if (sev[(size_t) i] < threshold)
        {
            ++i;
            continue;
        }

        const int start = i;
        int last = i, gap = 0;

        for (int j = i; j < numPoints; ++j)
        {
            if (sev[(size_t) j] >= threshold)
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

        double diffSum = 0.0, weightSum = 0.0;
        for (int j = start; j <= last; ++j)
        {
            const float s = sev[(size_t) j];
            z.score += s * s;
            diffSum += (double) (a[(size_t) j] - b[(size_t) j]) * (double) (s * s);
            weightSum += (double) (s * s);

            if (s > z.peak)
            {
                z.peak = s;
                z.fPeak = freqs[(size_t) j];
            }
        }

        z.diffDb = weightSum > 0.0 ? (float) (diffSum / weightSum) : 0.0f;
        z.level = z.peak >= 0.70f ? 2 : (z.peak >= 0.50f ? 1 : 0);
        out.push_back (z);
    }

    std::sort (out.begin(), out.end(), [] (const Zone& x, const Zone& y) { return x.score > y.score; });

    if (out.size() > 5)
        out.resize (5);
}

//==============================================================================
// Long-term average
void SpectrumEngine::accumulateAverage (float dt)
{
    for (int i = 0; i < numPoints; ++i)
    {
        sumMain[(size_t) i] += (double) dbToPower (newMain[(size_t) i]);
        sumSide[(size_t) i] += (double) dbToPower (newSide[(size_t) i]);
    }

    ++avgFrames;
    avgSeconds += dt;
    computeAverage();
}

void SpectrumEngine::accumulateMainOnly (float dt)
{
    for (int i = 0; i < numPoints; ++i)
        sumMainOnly[(size_t) i] += (double) dbToPower (newMain[(size_t) i]);

    ++mixAvgFrames;
    mixAvgSeconds += dt;

    for (int i = 0; i < numPoints; ++i)
        mixAvg[(size_t) i] = std::max (floorDb, 10.0f * std::log10 ((float) (sumMainOnly[(size_t) i] / mixAvgFrames) + 1.0e-15f));
}

void SpectrumEngine::notifySignalChanged()
{
    resetAverage();
    hiInitialised = false;
}

void SpectrumEngine::computeAverage()
{
    if (avgFrames <= 0)
        return;

    for (int i = 0; i < numPoints; ++i)
    {
        avgMain[(size_t) i] = std::max (floorDb, 10.0f * std::log10 ((float) (sumMain[(size_t) i] / avgFrames) + 1.0e-15f));
        avgSide[(size_t) i] = std::max (floorDb, 10.0f * std::log10 ((float) (sumSide[(size_t) i] / avgFrames) + 1.0e-15f));
    }

    instantSeverity (avgMain, avgSide, avgSeverity);
    findZones (avgSeverity, avgMain, avgSide, zonesAvg);
}

void SpectrumEngine::resetAverage()
{
    sumMain.fill (0.0);
    sumSide.fill (0.0);
    avgFrames = 0;
    avgSeconds = 0.0f;
    avgMain.fill (floorDb);
    avgSide.fill (floorDb);
    avgSeverity.fill (0.0f);
    zonesAvg.clear();

    sumMainOnly.fill (0.0);
    mixAvg.fill (floorDb);
    mixAvgFrames = 0;
    mixAvgSeconds = 0.0f;

    std::fill (hiSumMain.begin(), hiSumMain.end(), 0.0);
    std::fill (hiSumSide.begin(), hiSumSide.end(), 0.0);
    hiFrames = 0;
    peaksAvgMain.clear();
    peaksAvgSide.clear();
}

//==============================================================================
// Snapshot (freeze) and hand-over to the editor
void SpectrumEngine::freeze (bool useAverage)
{
    frozenMain = useAverage ? avgMain : curveMain;
    frozenSide = useAverage ? avgSide : curveSide;
    frozenWasAverage = useAverage;
    hasFrozen = true;
}

void SpectrumEngine::clearFreeze()
{
    hasFrozen = false;
}

void SpectrumEngine::fillSnapshot (Snapshot& out) const
{
    out.main = curveMain;
    out.side = curveSide;
    out.severity = severity;
    out.avgMain = avgMain;
    out.avgSide = avgSide;
    out.avgSeverity = avgSeverity;
    out.frozenMain = frozenMain;
    out.frozenSide = frozenSide;
    out.hasFrozen = hasFrozen;
    out.frozenWasAverage = frozenWasAverage;
    out.zonesLive = zonesLive;
    out.zonesAvg = zonesAvg;
    out.peaksLiveMain = peaksLiveMain;
    out.peaksLiveSide = peaksLiveSide;
    out.peaksAvgMain = peaksAvgMain;
    out.peaksAvgSide = peaksAvgSide;
    out.avgSeconds = avgSeconds;
    out.avgFrames = avgFrames;
    out.mixAvg = mixAvg;
    out.mixAvgFrames = mixAvgFrames;
    out.mixAvgSeconds = mixAvgSeconds;
}

//==============================================================================
// Peaks with a long FFT (about 1.5 Hz per bin at 48 kHz) so the note and cents are meaningful
void SpectrumEngine::analyseHi (const SampleRing& ring, std::vector<float>& power)
{
    ring.latest (hiTime.data(), hiSize);

    for (int i = 0; i < hiSize; ++i)
        hiBuf[(size_t) i] = hiTime[(size_t) i] * hiWindow[(size_t) i];

    std::fill (hiBuf.begin() + hiSize, hiBuf.end(), 0.0f);
    fftHi.performFrequencyOnlyForwardTransform (hiBuf.data());

    for (int k = 0; k < hiBins; ++k)
    {
        const float m = hiBuf[(size_t) k] * hiAmpScale;
        power[(size_t) k] = m * m;
    }
}

void SpectrumEngine::processHiRes (const SampleRing& mainRing, const SampleRing& sideRing, bool bothActive)
{
    analyseHi (mainRing, hiTmpMain);
    analyseHi (sideRing, hiTmpSide);

    // short time average so the peaks do not jump around
    const float a = hiInitialised ? 0.4f : 1.0f;
    for (int k = 0; k < hiBins; ++k)
    {
        hiSmoothMain[(size_t) k] += (hiTmpMain[(size_t) k] - hiSmoothMain[(size_t) k]) * a;
        hiSmoothSide[(size_t) k] += (hiTmpSide[(size_t) k] - hiSmoothSide[(size_t) k]) * a;
    }
    hiInitialised = true;

    if (bothActive)
    {
        for (int k = 0; k < hiBins; ++k)
        {
            hiSumMain[(size_t) k] += (double) hiTmpMain[(size_t) k];
            hiSumSide[(size_t) k] += (double) hiTmpSide[(size_t) k];
        }
        ++hiFrames;
    }

    findPeaks (hiSmoothMain, peaksLiveMain);
    findPeaks (hiSmoothSide, peaksLiveSide);

    if (hiFrames > 0)
    {
        for (int k = 0; k < hiBins; ++k)
            hiTmp[(size_t) k] = (float) (hiSumMain[(size_t) k] / hiFrames);
        findPeaks (hiTmp, peaksAvgMain);

        for (int k = 0; k < hiBins; ++k)
            hiTmp[(size_t) k] = (float) (hiSumSide[(size_t) k] / hiFrames);
        findPeaks (hiTmp, peaksAvgSide);
    }
}

void SpectrumEngine::findPeaks (const std::vector<float>& power, std::vector<Peak>& out)
{
    out.clear();

    const float binHz = (float) (sampleRate / (double) hiSize);
    constexpr int w = 6;           // a peak must be the maximum of +-6 bins
    constexpr int around = 40;     // ...and stand out from the average of +-40 bins
    constexpr float prominence = 9.0f;

    const int kLo = std::max (w + 1, (int) std::ceil (25.0f / binHz));
    const int kHi = std::min (hiBins - w - 2, (int) std::floor (std::min (8000.0f, 0.45f * (float) sampleRate) / binHz));
    if (kHi <= kLo + 20)
        return;

    // level in dB with the same tilt as the display, plus a prefix sum for local averages
    hiPrefix[0] = 0.0;
    float globalMax = floorDb;
    for (int k = 0; k < hiBins; ++k)
    {
        const float f = std::max (1.0f, (float) k * binHz);
        const float db = 10.0f * std::log10 (power[(size_t) k] + 1.0e-15f) + slope * std::log2 (f / 1000.0f);
        hiDb[(size_t) k] = db;
        hiPrefix[(size_t) k + 1] = hiPrefix[(size_t) k] + (double) db;

        if (k >= kLo && k <= kHi)
            globalMax = std::max (globalMax, db);
    }

    if (globalMax < -90.0f)
        return; // silence

    std::vector<Peak> candidates;

    for (int k = kLo; k <= kHi; ++k)
    {
        const float v = hiDb[(size_t) k];
        if (v < globalMax - 40.0f)
            continue;

        bool isMax = true;
        for (int j = 1; j <= w && isMax; ++j)
            isMax = v >= hiDb[(size_t) (k - j)] && v > hiDb[(size_t) (k + j)];
        if (! isMax)
            continue;

        const int lo = std::max (0, k - around), hi = std::min (hiBins - 1, k + around);
        const float mean = (float) ((hiPrefix[(size_t) hi + 1] - hiPrefix[(size_t) lo]) / (double) (hi - lo + 1));
        if (v - mean < prominence)
            continue;

        // parabolic interpolation of the level in dB for a sub-bin frequency
        const float al = hiDb[(size_t) k - 1], be = v, ga = hiDb[(size_t) k + 1];
        const float denom = al - 2.0f * be + ga;
        const float delta = std::abs (denom) > 1.0e-6f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (al - ga) / denom) : 0.0f;

        candidates.push_back ({ ((float) k + delta) * binHz, v });
    }

    std::sort (candidates.begin(), candidates.end(), [] (const Peak& x, const Peak& y) { return x.db > y.db; });

    for (const auto& c : candidates)
    {
        bool tooClose = false;
        for (const auto& kept : out)
            if (std::abs (std::log2 (c.freq / kept.freq)) < 1.0f / 3.0f)
                tooClose = true;

        if (! tooClose)
            out.push_back (c);

        if (out.size() >= 4)
            break;
    }
}
