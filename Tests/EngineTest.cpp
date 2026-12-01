// Offline sanity tests for the analysis engine, the band isolator and the note names.
#include "SpectrumEngine.h"
#include "BandIsolator.h"
#include "NoteName.h"

#include <cmath>
#include <cstdio>
#include <vector>

struct Tone
{
    float freq, amp;
};

static const double kSampleRate = 48000.0;

// Feeds `frames` blocks (1600 samples = 33 ms) of the given tones into the engine.
static void feed (SpectrumEngine& e, SampleRing& a, SampleRing& b, const std::vector<Tone>& ta,
                  const std::vector<Tone>& tb, int frames, long& n)
{
    const double twoPi = 6.283185307179586;
    float bufA[1600], bufB[1600];

    for (int frame = 0; frame < frames; ++frame)
    {
        for (int i = 0; i < 1600; ++i, ++n)
        {
            const double t = (double) n / kSampleRate;
            float x = 0.0f, y = 0.0f;
            for (const auto& tone : ta)
                x += tone.amp * (float) std::sin (twoPi * (double) tone.freq * t);
            for (const auto& tone : tb)
                y += tone.amp * (float) std::sin (twoPi * (double) tone.freq * t);
            bufA[i] = x;
            bufB[i] = y;
        }
        a.push (bufA, 1600);
        b.push (bufB, 1600);
        e.process (a, b, 1600.0f / (float) kSampleRate);
    }
}

static bool zoneAt (const std::vector<SpectrumEngine::Zone>& zones, float f, bool requireCritical, float* diff = nullptr)
{
    for (const auto& z : zones)
        if (z.fLo <= f && z.fHi >= f && (! requireCritical || z.level == 2))
        {
            if (diff != nullptr)
                *diff = z.diffDb;
            return true;
        }
    return false;
}

static bool near (float a, float b, float tol) { return std::abs (a - b) <= tol; }

//==============================================================================
static bool runCollisionTest (float slopeDbPerOct, bool requireCritical)
{
    SpectrumEngine engine;
    engine.prepare (kSampleRate);
    engine.setParams (slopeDbPerOct, 1.0f / 6.0f, 30.0f, 20.0f);

    SampleRing a, b;
    long n = 0;
    feed (engine, a, b, { { 100.0f, 0.4f }, { 3000.0f, 0.4f } }, { { 100.0f, 0.4f }, { 8000.0f, 0.4f } }, 120, n);

    const bool found = zoneAt (engine.getZones(), 100.0f, requireCritical);
    const bool falsePositive = zoneAt (engine.getZones(), 3000.0f, false) || zoneAt (engine.getZones(), 8000.0f, false);

    std::printf ("collision, slope %.1f: 100 Hz zone %s, false positives %s\n", slopeDbPerOct,
                 found ? "yes" : "NO", falsePositive ? "YES" : "none");
    return found && ! falsePositive;
}

static bool runAverageTest()
{
    SpectrumEngine engine;
    engine.prepare (kSampleRate);
    engine.setParams (0.0f, 1.0f / 6.0f, 30.0f, 20.0f);

    SampleRing a, b;
    long n = 0;
    SpectrumEngine::Snapshot snap;

    feed (engine, a, b, { { 100.0f, 0.4f }, { 3000.0f, 0.4f } }, { { 100.0f, 0.4f }, { 8000.0f, 0.4f } }, 100, n);
    engine.fillSnapshot (snap);
    const int framesAfterSound = snap.avgFrames;
    const bool avgZone = zoneAt (snap.zonesAvg, 100.0f, true);

    feed (engine, a, b, {}, {}, 60, n); // both tracks silent: must not be averaged
    engine.fillSnapshot (snap);
    // the 8192-sample window needs about 5 blocks to forget the sound, then silence must not count
    const bool silenceIgnored = snap.avgFrames <= framesAfterSound + 6;

    engine.resetAverage();
    engine.fillSnapshot (snap);
    const bool resetOk = snap.avgFrames == 0 && snap.zonesAvg.empty() && snap.avgSeconds == 0.0f;

    std::printf ("average: frames %d, average zone at 100 Hz %s, silence ignored %s, reset %s\n", framesAfterSound,
                 avgZone ? "yes" : "NO", silenceIgnored ? "yes" : "NO", resetOk ? "ok" : "FAILED");
    return framesAfterSound > 50 && avgZone && silenceIgnored && resetOk;
}

static bool runDominanceTest()
{
    SpectrumEngine engine;
    engine.prepare (kSampleRate);
    engine.setParams (0.0f, 1.0f / 6.0f, 30.0f, 20.0f);

    SampleRing a, b;
    long n = 0;
    // this track is 6 dB louder than the sidechain track at 100 Hz
    feed (engine, a, b, { { 100.0f, 0.4f }, { 3000.0f, 0.4f } }, { { 100.0f, 0.2f }, { 8000.0f, 0.4f } }, 120, n);

    float diff = 0.0f;
    const bool found = zoneAt (engine.getZones(), 100.0f, false, &diff);
    std::printf ("dominance: zone %s, this track minus sidechain = %.1f dB (expected about +6)\n", found ? "yes" : "NO", diff);
    return found && diff > 4.0f && diff < 8.0f;
}

static bool runPeakTest()
{
    SpectrumEngine engine;
    engine.prepare (kSampleRate);
    engine.setParams (0.0f, 1.0f / 6.0f, 30.0f, 20.0f);

    SampleRing a, b;
    long n = 0;
    feed (engine, a, b, { { 55.0f, 0.5f }, { 440.0f, 0.3f } }, { { 98.0f, 0.5f } }, 200, n);

    auto find = [] (const std::vector<SpectrumEngine::Peak>& peaks, float f, float tolHz)
    {
        for (const auto& p : peaks)
            if (near (p.freq, f, tolHz))
                return p.freq;
        return -1.0f;
    };

    const float p55 = find (engine.getPeaksMain(), 55.0f, 0.6f);
    const float p440 = find (engine.getPeaksMain(), 440.0f, 1.0f);
    const float p98 = find (engine.getPeaksSide(), 98.0f, 0.6f);

    std::printf ("peaks: 55 Hz -> %.2f, 440 Hz -> %.2f, 98 Hz (sidechain) -> %.2f\n", p55, p440, p98);
    return p55 > 0.0f && p440 > 0.0f && p98 > 0.0f;
}

static bool runNoteTest()
{
    const auto a4 = noteLabel (440.0f), g2 = noteLabel (97.9989f), c4 = noteLabel (261.6256f), flat = noteLabel (100.0f);
    std::printf ("notes: 440 -> %s, 97.9989 -> %s, 261.6256 -> %s, 100 -> %s\n", a4.toRawUTF8(), g2.toRawUTF8(), c4.toRawUTF8(), flat.toRawUTF8());
    return a4 == "A4 +0c" && g2 == "G2 +0c" && c4 == "C4 +0c" && flat == "G2 +35c";
}

//==============================================================================
// Band isolator: unity at the centre, strong attenuation away from it.
static float isolatorGainDb (float toneHz, float centreHz, float bwOct)
{
    BandIsolator iso;
    iso.prepare (kSampleRate);
    iso.setBand (centreHz, bwOct);

    const double twoPi = 6.283185307179586;
    double inSum = 0.0, outSum = 0.0;
    for (int i = 0; i < 96000; ++i)
    {
        const float x = 0.5f * (float) std::sin (twoPi * (double) toneHz * (double) i / kSampleRate);
        const float y = iso.process (x);
        if (i >= 48000)
        {
            inSum += (double) x * (double) x;
            outSum += (double) y * (double) y;
        }
    }
    return (float) (10.0 * std::log10 (outSum / inSum + 1.0e-20));
}

static bool runIsolatorTest()
{
    const float centre = isolatorGainDb (1000.0f, 1000.0f, 1.0f / 3.0f);
    const float oneOct = isolatorGainDb (2000.0f, 1000.0f, 1.0f / 3.0f);
    const float twoOct = isolatorGainDb (4000.0f, 1000.0f, 1.0f / 3.0f);
    const float below = isolatorGainDb (250.0f, 1000.0f, 1.0f / 3.0f);

    std::printf ("isolator 1/3 oct @1 kHz: centre %.1f dB, +1 oct %.1f dB, +2 oct %.1f dB, -2 oct %.1f dB\n",
                 centre, oneOct, twoOct, below);
    return std::abs (centre) < 1.0f && oneOct < -20.0f && twoOct < -35.0f && below < -35.0f;
}

int main()
{
    const bool results[] = { runCollisionTest (0.0f, true), runCollisionTest (4.5f, false), runAverageTest(),
                             runDominanceTest(), runPeakTest(), runNoteTest(), runIsolatorTest() };

    int failed = 0;
    for (bool ok : results)
        failed += ok ? 0 : 1;

    std::printf (failed == 0 ? "ALL TESTS PASSED\n" : "%d TEST(S) FAILED\n", failed);
    return failed == 0 ? 0 : 1;
}
