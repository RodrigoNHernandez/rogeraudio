// End-to-end test of the processor with several sidechain inputs:
//   this track  = 100 Hz + 3 kHz
//   sidechain 1 = 100 Hz + 8 kHz
//   sidechain 2 = 100 Hz + 5 kHz     (sidechain 3 and 4 disabled)
#include "PluginProcessor.h"

#include <cmath>
#include <cstdio>

static const double kSr = 48000.0;
static const int kBlock = 512;

struct Rig
{
    RogerProcessor proc;
    juce::AudioBuffer<float> buffer { 6, kBlock };
    long n = 0;

    Rig()
    {
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses = { juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo(),
                              juce::AudioChannelSet::disabled(), juce::AudioChannelSet::disabled() };
        layout.outputBuses = { juce::AudioChannelSet::stereo() };

        if (! proc.setBusesLayout (layout))
            std::printf ("could not set the bus layout\n");

        proc.prepareToPlay (kSr, kBlock);
    }

    // processes one block and returns the RMS of the output of this track (channel 0)
    float block()
    {
        const double twoPi = 6.283185307179586;
        for (int i = 0; i < kBlock; ++i, ++n)
        {
            const double t = (double) n / kSr;
            const float main = 0.3f * (float) std::sin (twoPi * 100.0 * t) + 0.3f * (float) std::sin (twoPi * 3000.0 * t);
            const float sc1 = 0.3f * (float) std::sin (twoPi * 100.0 * t) + 0.3f * (float) std::sin (twoPi * 8000.0 * t);
            const float sc2 = 0.3f * (float) std::sin (twoPi * 100.0 * t) + 0.3f * (float) std::sin (twoPi * 5000.0 * t);
            for (int ch = 0; ch < 2; ++ch)
            {
                buffer.setSample (ch, i, main);
                buffer.setSample (2 + ch, i, sc1);
                buffer.setSample (4 + ch, i, sc2);
            }
        }

        juce::MidiBuffer midi;
        proc.processBlock (buffer, midi);

        double sum = 0.0;
        for (int i = 0; i < kBlock; ++i)
            sum += (double) buffer.getSample (0, i) * (double) buffer.getSample (0, i);
        return (float) std::sqrt (sum / kBlock);
    }

    void run (double seconds)
    {
        const int blocks = (int) (seconds * kSr / kBlock);
        for (int b = 0; b < blocks; ++b)
        {
            block();
            juce::Thread::sleep ((int) (1000.0 * kBlock / kSr)); // real time, so the analysis thread keeps up
        }
    }
};

static bool zoneAt (const std::vector<SpectrumEngine::Zone>& zones, float f)
{
    for (const auto& z : zones)
        if (z.fLo <= f && z.fHi >= f)
            return true;
    return false;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    Rig rig;

    rig.run (4.0);

    MultiSnapshot snap;
    rig.proc.getSnapshot (snap);

    // source 0 = Sidechain 1, source 1 = Sidechain 2; Sidechain 3 and 4 are disabled in the layout
    const bool enabledOk = snap.enabled[0] && snap.enabled[1] && ! snap.enabled[2] && ! snap.enabled[3];
    const bool zone1 = zoneAt (snap.src[0].zonesLive, 100.0f);
    const bool zone2 = zoneAt (snap.src[1].zonesLive, 100.0f);
    const bool noFalse = ! zoneAt (snap.src[0].zonesLive, 3000.0f) && ! zoneAt (snap.src[1].zonesLive, 3000.0f);
    const bool avgOk = snap.src[0].avgFrames > 20 && snap.src[1].avgFrames > 20;

    std::printf ("sources enabled: %d %d %d %d (expected 1 1 0 0)\n", (int) snap.enabled[0], (int) snap.enabled[1],
                 (int) snap.enabled[2], (int) snap.enabled[3]);
    std::printf ("100 Hz collision with sidechain 1: %s, with sidechain 2: %s, false positives: %s\n",
                 zone1 ? "yes" : "NO", zone2 ? "yes" : "NO", noFalse ? "none" : "YES");
    std::printf ("average frames: sidechain 1 %d, sidechain 2 %d\n", snap.src[0].avgFrames, snap.src[1].avgFrames);

    // frequency solo at 5 kHz: only sidechain 2 has energy there
    auto soloRms = [&rig] (int source)
    {
        rig.proc.setSoloSource (source);
        rig.proc.setSolo (true, 5000.0f);
        float rms = 0.0f;
        for (int b = 0; b < 40; ++b)
            rms = rig.block();
        rig.proc.setSolo (false, 5000.0f);
        for (int b = 0; b < 20; ++b)
            rig.block();
        return rms;
    };

    const float sc2Only = soloRms (21);   // sidechain 2 only
    const float sc1Only = soloRms (20);   // sidechain 1 only
    const float mainOnly = soloRms (1);   // this track only
    const float all = soloRms (0);        // this track + all sidechains

    std::printf ("solo at 5 kHz, output RMS: sidechain 2 only %.3f (expect about 0.21), sidechain 1 only %.4f, "
                 "this track only %.4f, all %.3f\n", sc2Only, sc1Only, mainOnly, all);

    const bool soloOk = sc2Only > 0.15f && sc2Only < 0.27f && sc1Only < 0.02f && mainOnly < 0.02f && all > 0.15f;

    // after the solo is released the audio must be untouched again (this track = 100 Hz + 3 kHz, 0.3 each)
    const float restored = rig.block();
    const bool restoredOk = std::abs (restored - 0.3f) < 0.02f; // sqrt(2 * 0.3^2 / 2) = 0.3
    std::printf ("output after releasing the solo: RMS %.3f (expect 0.300)\n", restored);

    const bool ok = enabledOk && zone1 && zone2 && noFalse && avgOk && soloOk && restoredOk;
    std::printf (ok ? "ALL PROCESSOR TESTS PASSED\n" : "PROCESSOR TEST FAILED\n");
    return ok ? 0 : 1;
}
