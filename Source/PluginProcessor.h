#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "SpectrumEngine.h"
#include "BandIsolator.h"
#include "LoudnessMeter.h"
#include "ReferenceData.h"

// Pass-through analyser. Input 0 = this track; inputs 1..4 = up to four sidechain sources
// (how many can be used depends on the host). The audio is only changed by the frequency solo.
constexpr int kNumSources = 4;

class RogerProcessor;

// The loaded reference track as the editor needs it (curves already mapped to the display)
struct ReferenceView
{
    bool valid = false, loading = false;
    juce::String name, error;
    float lufs = -120.0f, durationSeconds = 0.0f, progress = 0.0f;
    SpectrumEngine::Curve mid {}, side {};
};

// Results for every sidechain source, copied under a lock for the editor.
struct MultiSnapshot
{
    std::array<SpectrumEngine::Snapshot, kNumSources> src;
    std::array<bool, kNumSources> enabled {}; // source 0 is always shown
    ReferenceView reference;
    float lufsMomentary = -120.0f, lufsShortTerm = -120.0f, lufsIntegrated = -120.0f; // of this track
    int channelMode = 0;                                                               // 0 = Mid, 1 = Side
};

// Analyses a reference file on its own thread.
class ReferenceLoader : public juce::Thread
{
public:
    explicit ReferenceLoader (RogerProcessor& p) : juce::Thread ("Roger reference"), owner (p) {}

    void load (const juce::File& f)
    {
        stopThread (10000);
        file = f;
        progress.store (0.0f);
        loading.store (true);
        startThread (juce::Thread::Priority::low);
    }

    void run() override;

    std::atomic<float> progress { 0.0f };
    std::atomic<bool> loading { false };

private:
    RogerProcessor& owner;
    juce::File file;
};

// Runs the spectrum analysis about 30 times per second, whether or not the editor is open.
class AnalysisThread : public juce::Thread
{
public:
    explicit AnalysisThread (RogerProcessor& p) : juce::Thread ("Roger analysis"), owner (p) {}
    void run() override;

private:
    RogerProcessor& owner;
};

class RogerProcessor : public juce::AudioProcessor
{
public:
    RogerProcessor();
    ~RogerProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Roger"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // Called by the editor timer (message thread)
    // Called by the analysis thread
    void updateAnalysis (float dtSeconds);

    // Called by the editor (all thread-safe)
    void getSnapshot (MultiSnapshot& out) const
    {
        const juce::ScopedLock sl (engineLock);
        for (int k = 0; k < kNumSources; ++k)
        {
            engines[(size_t) k].fillSnapshot (out.src[(size_t) k]);
            out.enabled[(size_t) k] = (k == 0) || scEnabled[(size_t) k].load();
        }

        out.reference.valid = reference.valid;
        out.reference.name = reference.name;
        out.reference.lufs = reference.lufs;
        out.reference.durationSeconds = reference.durationSeconds;
        out.reference.error = refError;
        out.reference.loading = referenceLoader.loading.load();
        out.reference.progress = referenceLoader.progress.load();
        out.reference.mid = refCurveMid;
        out.reference.side = refCurveSide;

        out.lufsMomentary = mainLoud.getMomentary();
        out.lufsShortTerm = mainLoud.getShortTerm();
        out.lufsIntegrated = mainLoud.getIntegrated();
        out.channelMode = (int) apvts.getRawParameterValue ("channel")->load();
    }

    void resetAverage()
    {
        {
            const juce::ScopedLock sl (engineLock);
            for (auto& e : engines)
                e.resetAverage();
        }
        loudResetRequested.store (true); // the loudness measurement restarts together with the average
    }

    void captureSnapshot (bool useAverage)
    {
        const juce::ScopedLock sl (engineLock);
        for (auto& e : engines)
            e.freeze (useAverage);
    }

    void clearSnapshot()
    {
        const juce::ScopedLock sl (engineLock);
        for (auto& e : engines)
            e.clearFreeze();
    }

    bool hasSnapshot() const
    {
        const juce::ScopedLock sl (engineLock);
        return engines[0].hasFreeze();
    }

    // Frequency solo (set from the editor): while active, the output is replaced by a band-pass of
    // the chosen region. source: 0 = this track + all sidechains, 1 = this track only, 2 = all sidechains only,
    // 10 + k = this track + sidechain k, 20 + k = sidechain k only (k = 0..3)
    void setSolo (bool active, float freqHz) noexcept { soloFreq.store (freqHz); soloActive.store (active); }
    void setSoloSource (int source) noexcept { soloSource.store (source); }
    void setSoloBandwidth (float octaves) noexcept { soloBwOct.store (octaves); }
    float getSoloBandwidth() const noexcept { return soloBwOct.load(); }

    // Reference track (compare this track with a reference, like a tonal balance meter)
    void loadReferenceFile (const juce::File& file)
    {
        {
            const juce::ScopedLock sl (engineLock);
            refError = {};
        }
        referenceLoader.load (file);
    }

    void clearReference()
    {
        referenceLoader.stopThread (10000);
        referenceLoader.loading.store (false);

        const juce::ScopedLock sl (engineLock);
        reference = {};
        refError = {};
        ++refVersion;
        matchOffsetDb.store (0.0f);
    }

    void finishReferenceLoad (bool ok, ReferenceData&& data, const juce::String& error)
    {
        const juce::ScopedLock sl (engineLock);
        if (ok)
        {
            reference = std::move (data);
            refError = {};
            matchOffsetDb.store (0.0f);
        }
        else
        {
            refError = error;
        }
        ++refVersion;
    }

    void setRefGain (float db) noexcept { refGainDb.store (db); }
    float getRefGain() const noexcept { return refGainDb.load(); }
    void setMatchOffset (float db) noexcept { matchOffsetDb.store (db); }
    float getMatchOffset() const noexcept { return matchOffsetDb.load(); }

    float getSidechainPeak (int k) const noexcept { return scPeak[(size_t) k].load(); }
    float getMainPeak() const noexcept { return mainPeak.load(); }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static BusesProperties makeBuses();

    SampleRing mainRing;
    std::array<SampleRing, kNumSources> scRings;
    std::array<SpectrumEngine, kNumSources> engines; // one analysis per (this track, source k) pair
    mutable juce::CriticalSection engineLock;
    uint64_t lastRingPos = 0;
    int lastChannelMode = 0;
    AnalysisThread analysisThread { *this };

    // loudness of this track (BS.1770) and reference data
    LoudnessMeter mainLoud;
    std::atomic<bool> loudResetRequested { false };
    ReferenceData reference;
    juce::String refError;
    uint64_t refVersion = 0, refCurvesVersion = ~(uint64_t) 0;
    float refCurvesSmooth = -1.0f, refCurvesSlope = -999.0f;
    SpectrumEngine::Curve refCurveMid {}, refCurveSide {};
    std::atomic<float> refGainDb { 0.0f }, matchOffsetDb { 0.0f };
    ReferenceLoader referenceLoader { *this };

    void updateReferenceCurves (float smoothOct, float slopeDb);

    static constexpr int chunk = 2048;
    std::array<float, chunk> mono {};
    std::array<float, chunk> zeros {};

    void processSolo (juce::AudioBuffer<float>& buffer);

    std::array<std::atomic<float>, kNumSources> scPeak {};
    std::array<std::atomic<bool>, kNumSources> scEnabled {};
    std::atomic<float> mainPeak { 0.0f };

    // frequency solo
    std::atomic<bool> soloActive { false };
    std::atomic<float> soloFreq { 1000.0f }, soloBwOct { 1.0f / 3.0f };
    std::atomic<int> soloSource { 0 };
    std::array<BandIsolator, 2 + 2 * kNumSources> bands; // 0/1 = this track L/R, then L/R of each sidechain
    double currentSampleRate = 48000.0;
    float soloGainNow = 0.0f, soloFreqNow = 1000.0f;
    bool soloWasActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RogerProcessor)
};
