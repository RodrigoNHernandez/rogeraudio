// Offline sanity tests for the analysis engine, the band isolator and the note names.
#include "SpectrumEngine.h"
#include "BandIsolator.h"
#include "NoteName.h"
#include "LoudnessMeter.h"
#include "ReferenceData.h"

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


//==============================================================================
// Loudness meter (BS.1770)
static bool runLoudnessTest()
{
    // K-weighting stage 1 at 48 kHz must match the values published in the standard
    double b0, b1, b2, a1, a2;
    LoudnessMeter::shelfCoefficients (48000.0, b0, b1, b2, a1, a2);
    const bool coeffOk = near ((float) b0, 1.53512485958697f, 1.0e-4f) && near ((float) a1, -1.69065929318241f, 1.0e-4f);

    auto measure = [] (bool stereo)
    {
        LoudnessMeter m;
        m.prepare (48000.0);
        const double twoPi = 6.283185307179586;
        std::vector<float> x (4800);
        long n = 0;
        for (int block = 0; block < 200; ++block) // 20 s
        {
            for (auto& v : x)
                v = 0.1f * (float) std::sin (twoPi * 1000.0 * (double) (n++) / 48000.0); // -20 dBFS peak
            m.process (x.data(), stereo ? x.data() : nullptr, (int) x.size());
        }
        return m.getIntegrated();
    };

    const float st = measure (true);
    const float mono = measure (false);
    std::printf ("loudness: K-weighting coefficients %s, stereo -20 dBFS sine = %.2f LUFS (expect -20.0), single channel = %.2f (expect -23.0)\n",
                 coeffOk ? "ok" : "WRONG", st, mono);
    return coeffOk && near (st, -20.0f, 0.15f) && near (mono, -23.0f, 0.15f);
}

// Reference analysis from a real file
static bool runReferenceTest()
{
    const double sr = 44100.0;
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("roger_test_reference.wav");
    tmp.deleteFile();

    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream (tmp.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 2, 16, {}, 0));
        if (writer == nullptr)
        {
            std::printf ("reference: could not create the test file\n");
            return false;
        }
        stream.release();

        const double twoPi = 6.283185307179586;
        juce::AudioBuffer<float> buf (2, 44100);
        long n = 0;
        for (int sec = 0; sec < 12; ++sec)
        {
            for (int i = 0; i < 44100; ++i, ++n)
            {
                const double t = (double) n / sr;
                const float v = 0.1f * (float) std::sin (twoPi * 100.0 * t) + 0.1f * (float) std::sin (twoPi * 3000.0 * t);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
            writer->writeFromAudioSampleBuffer (buf, 0, 44100);
        }
    }

    ReferenceData ref;
    std::atomic<float> progress { 0.0f };
    juce::String error;
    const bool loaded = ReferenceAnalyzer::analyseFile (tmp, ref, progress, [] { return false; }, error);

    // the same signal measured directly
    LoudnessMeter direct;
    direct.prepare (sr);
    {
        const double twoPi = 6.283185307179586;
        std::vector<float> x (4410);
        long n = 0;
        for (int block = 0; block < 120; ++block)
        {
            for (auto& v : x)
            {
                const double t = (double) (n++) / sr;
                v = 0.1f * (float) std::sin (twoPi * 100.0 * t) + 0.1f * (float) std::sin (twoPi * 3000.0 * t);
            }
            direct.process (x.data(), x.data(), (int) x.size());
        }
    }

    bool spectrumOk = false, sideOk = false;
    if (loaded)
    {
        SpectrumEngine::Curve mid {}, side {};
        SpectrumEngine::powerToCurve (ref.powMid, ref.sampleRate, 0.0f, 0.0f, mid);
        SpectrumEngine::powerToCurve (ref.powSide, ref.sampleRate, 0.0f, 0.0f, side);

        auto at = [] (const SpectrumEngine::Curve& c, float f)
        {
            const int i = (int) std::round (std::log10 (f / SpectrumEngine::minFreq) / 3.0f * (float) (SpectrumEngine::numPoints - 1));
            float best = -999.0f;
            for (int k = i - 6; k <= i + 6; ++k)
                best = std::max (best, c[(size_t) std::clamp (k, 0, SpectrumEngine::numPoints - 1)]);
            return best;
        };

        const float a = at (mid, 100.0f), b = at (mid, 3000.0f), c = at (mid, 800.0f), sideLevel = at (side, 100.0f);
        std::printf ("reference: peaks at 100 Hz %.1f dB, 3 kHz %.1f dB (expect about -20), 800 Hz %.1f dB (empty), side at 100 Hz %.1f dB\n",
                     a, b, c, sideLevel);
        spectrumOk = a > -23.0f && a < -17.5f && b > -23.0f && b < -17.5f && c < -60.0f;
        sideOk = sideLevel < -80.0f; // left = right: no side content
    }

    // saving in the plugin state keeps the curve
    bool roundTrip = false;
    if (loaded)
    {
        const auto decoded = ReferenceAnalyzer::decodePower (ReferenceAnalyzer::encodePower (ref.powMid));
        roundTrip = decoded.size() == ref.powMid.size();
        for (size_t k = 0; roundTrip && k < decoded.size(); k += 17)
        {
            const float original = 10.0f * std::log10 (ref.powMid[k] + 1.0e-25f);
            const float restored = 10.0f * std::log10 (decoded[k] + 1.0e-25f);
            if (original > -240.0f && std::abs (original - restored) > 0.02f)
                roundTrip = false;
        }
    }

    std::printf ("reference: loaded %s%s, loudness %.2f LUFS (direct measurement %.2f), duration %.1f s, state encode/decode %s\n",
                 loaded ? "yes" : "NO", loaded ? "" : (" (" + error + ")").toRawUTF8(), loaded ? ref.lufs : 0.0f,
                 direct.getIntegrated(), loaded ? ref.durationSeconds : 0.0f, roundTrip ? "ok" : "FAILED");

    tmp.deleteFile();
    return loaded && near (ref.lufs, direct.getIntegrated(), 0.15f) && spectrumOk && sideOk && roundTrip;
}

int main()
{
    const bool results[] = { runCollisionTest (0.0f, true), runCollisionTest (4.5f, false), runAverageTest(),
                             runDominanceTest(), runPeakTest(), runNoteTest(), runIsolatorTest(),
                             runLoudnessTest(), runReferenceTest() };

    int failed = 0;
    for (bool ok : results)
        failed += ok ? 0 : 1;

    std::printf (failed == 0 ? "ALL TESTS PASSED\n" : "%d TEST(S) FAILED\n", failed);
    return failed == 0 ? 0 : 1;
}
