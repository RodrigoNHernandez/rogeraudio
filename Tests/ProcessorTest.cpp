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

    // ---- loudness of this track: stereo sine at -20 dBFS peak on both channels -> about -20 LUFS (checked on a fresh rig)
    // ---- Mid / Side: tone A is in both channels (Mid), tone B is out of phase (Side)
    struct MsRig
    {
        RogerProcessor proc;
        juce::AudioBuffer<float> buffer { 2, kBlock };
        long n = 0;

        MsRig()
        {
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses = { juce::AudioChannelSet::stereo(), juce::AudioChannelSet::disabled(), juce::AudioChannelSet::disabled(),
                                  juce::AudioChannelSet::disabled(), juce::AudioChannelSet::disabled() };
            layout.outputBuses = { juce::AudioChannelSet::stereo() };
            proc.setBusesLayout (layout);
            proc.prepareToPlay (kSr, kBlock);
        }

        void run (double seconds)
        {
            const double twoPi = 6.283185307179586;
            const int blocks = (int) (seconds * kSr / kBlock);
            for (int b = 0; b < blocks; ++b)
            {
                for (int i = 0; i < kBlock; ++i, ++n)
                {
                    const double t = (double) n / kSr;
                    const float mid = 0.1f * (float) std::sin (twoPi * 300.0 * t);   // same in L and R
                    const float side = 0.1f * (float) std::sin (twoPi * 2000.0 * t); // opposite in L and R
                    buffer.setSample (0, i, mid + side);
                    buffer.setSample (1, i, mid - side);
                }
                juce::MidiBuffer midi;
                proc.processBlock (buffer, midi);
                juce::Thread::sleep ((int) (1000.0 * kBlock / kSr));
            }
        }

        // level (dB) of this track's curve around f
        float levelAt (float f)
        {
            MultiSnapshot snap;
            proc.getSnapshot (snap);
            const int i = (int) std::round (std::log10 (f / SpectrumEngine::minFreq) / 3.0f * (float) (SpectrumEngine::numPoints - 1));
            float best = -999.0f;
            for (int k = i - 8; k <= i + 8; ++k)
                best = std::max (best, snap.src[0].main[(size_t) std::clamp (k, 0, SpectrumEngine::numPoints - 1)]);
            return best;
        }
    };

    bool msOk = false, loudOk = false, refOk = false, stateOk = false;
    {
        MsRig ms;
        ms.run (3.0);
        const float midA = ms.levelAt (300.0f), midB = ms.levelAt (2000.0f);

        MultiSnapshot snap;
        ms.proc.getSnapshot (snap);
        // stereo: L = mid + side, R = mid - side -> each channel has peak 0.1 of each tone
        loudOk = snap.lufsIntegrated > -40.0f && snap.lufsIntegrated < -10.0f;
        std::printf ("loudness of this track: integrated %.1f LUFS, momentary %.1f\n", snap.lufsIntegrated, snap.lufsMomentary);

        if (auto* ch = ms.proc.apvts.getParameter ("channel"))
            ch->setValueNotifyingHost (1.0f); // Side
        ms.run (3.0);
        const float sideA = ms.levelAt (300.0f), sideB = ms.levelAt (2000.0f);

        std::printf ("mid/side: Mid view -> 300 Hz %.1f dB, 2 kHz %.1f dB | Side view -> 300 Hz %.1f dB, 2 kHz %.1f dB\n",
                     midA, midB, sideA, sideB);
        msOk = midA > midB + 40.0f && sideB > sideA + 40.0f;

        // ---- reference file loaded through the processor, and kept in the saved state
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("roger_proc_reference.wav");
        tmp.deleteFile();
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::FileOutputStream> stream (tmp.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), 44100.0, 2, 16, {}, 0));
            stream.release();
            juce::AudioBuffer<float> buf (2, 44100);
            long n = 0;
            for (int sec = 0; sec < 8; ++sec)
            {
                for (int i = 0; i < 44100; ++i, ++n)
                {
                    const float v = 0.2f * (float) std::sin (6.283185307179586 * 1000.0 * (double) n / 44100.0);
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                writer->writeFromAudioSampleBuffer (buf, 0, 44100);
            }
        }

        ms.proc.loadReferenceFile (tmp);
        for (int w = 0; w < 100; ++w)
        {
            juce::Thread::sleep (100);
            ms.proc.getSnapshot (snap);
            if (! snap.reference.loading && snap.reference.valid)
                break;
        }

        refOk = snap.reference.valid && std::abs (snap.reference.lufs - (-14.0f)) < 0.6f;
        std::printf ("reference via processor: valid %s, %.2f LUFS (expect about -14), name %s\n",
                     snap.reference.valid ? "yes" : "NO", snap.reference.lufs, snap.reference.name.toRawUTF8());

        // state round trip into a brand-new processor
        juce::MemoryBlock state;
        ms.proc.getStateInformation (state);

        MsRig restored;
        restored.proc.setStateInformation (state.getData(), (int) state.getSize());
        juce::Thread::sleep (300);
        MultiSnapshot snap2;
        restored.proc.getSnapshot (snap2);
        stateOk = snap2.reference.valid && std::abs (snap2.reference.lufs - snap.reference.lufs) < 0.01f
                  && snap2.reference.name == snap.reference.name;
        std::printf ("reference restored from the saved state: %s (%zu bytes of state)\n", stateOk ? "yes" : "NO", state.getSize());

        tmp.deleteFile();
    }

    const bool ok = enabledOk && zone1 && zone2 && noFalse && avgOk && soloOk && restoredOk && msOk && loudOk && refOk && stateOk;
    std::printf (ok ? "ALL PROCESSOR TESTS PASSED\n" : "PROCESSOR TEST FAILED\n");
    return ok ? 0 : 1;
}
