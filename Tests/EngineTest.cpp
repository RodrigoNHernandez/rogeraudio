// Offline sanity test: track A = 100 Hz + 3 kHz, track B = 100 Hz + 8 kHz.
// The only real collision is around 100 Hz.
//  - flat display (slope 0): the collision must be classified as critical
//  - tilted display (slope 4.5 dB/oct): it must still be detected, with no false positives
#include "SpectrumEngine.h"
#include "BandIsolator.h"

#include <cmath>
#include <cstdio>

static bool run (float slopeDbPerOct, bool requireCritical)
{
    const double sr = 48000.0;
    SpectrumEngine engine;
    engine.prepare (sr);
    engine.setParams (slopeDbPerOct, 1.0f / 6.0f, 30.0f, 20.0f);

    SampleRing a, b;
    const double twoPi = 6.283185307179586;
    long n = 0;
    float bufA[1600], bufB[1600];

    for (int frame = 0; frame < 120; ++frame)
    {
        for (int i = 0; i < 1600; ++i, ++n)
        {
            const double t = (double) n / sr;
            bufA[i] = 0.4f * (float) std::sin (twoPi * 100.0 * t) + 0.4f * (float) std::sin (twoPi * 3000.0 * t);
            bufB[i] = 0.4f * (float) std::sin (twoPi * 100.0 * t) + 0.4f * (float) std::sin (twoPi * 8000.0 * t);
        }
        a.push (bufA, 1600);
        b.push (bufB, 1600);
        engine.process (a, b, 1600.0f / (float) sr);
    }

    bool found100 = false, falsePositive = false;

    std::printf ("slope %.1f dB/oct\n", slopeDbPerOct);
    for (const auto& z : engine.getZones())
    {
        std::printf ("  zone %.0f-%.0f Hz  peak@%.0f Hz  sev %.2f  level %d\n", z.fLo, z.fHi, z.fPeak, z.peak, z.level);
        if (z.fLo <= 100.0f && z.fHi >= 100.0f && (! requireCritical || z.level == 2))
            found100 = true;
        if ((z.fLo <= 3000.0f && z.fHi >= 3000.0f) || (z.fLo <= 8000.0f && z.fHi >= 8000.0f))
            falsePositive = true;
    }

    std::printf ("  found 100 Hz collision: %s, false positives: %s\n", found100 ? "yes" : "NO", falsePositive ? "YES" : "none");
    return found100 && ! falsePositive;
}


// Band isolator: unity at the centre, strong attenuation away from it.
static float isolatorGainDb (float toneHz, float centreHz, float bwOct)
{
    const double sr = 48000.0;
    BandIsolator iso;
    iso.prepare (sr);
    iso.setBand (centreHz, bwOct);

    const double twoPi = 6.283185307179586;
    double inSum = 0.0, outSum = 0.0;
    for (int i = 0; i < 96000; ++i)
    {
        const float x = 0.5f * (float) std::sin (twoPi * (double) toneHz * (double) i / sr);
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
    const float edge = isolatorGainDb (1000.0f * std::pow (2.0f, 1.0f / 6.0f), 1000.0f, 1.0f / 3.0f);

    std::printf ("isolator 1/3 oct @1 kHz: centre %.1f dB, band edge %.1f dB, +1 oct %.1f dB, +2 oct %.1f dB, -2 oct %.1f dB\n",
                 centre, edge, oneOct, twoOct, below);

    return std::abs (centre) < 1.0f && oneOct < -20.0f && twoOct < -35.0f && below < -35.0f;
}

int main()
{
    const bool flat = run (0.0f, true);
    const bool tilted = run (4.5f, false);
    const bool iso = runIsolatorTest();
    return (flat && tilted && iso) ? 0 : 1;
}
