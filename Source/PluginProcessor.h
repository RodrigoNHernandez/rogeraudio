#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "SpectrumEngine.h"
#include "BandIsolator.h"

// Pass-through analyser: audio is never modified. Input 0 = this track,
// input 1 = sidechain (the track chosen in the host).
class RogerProcessor;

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
    void getSnapshot (SpectrumEngine::Snapshot& out) const
    {
        const juce::ScopedLock sl (engineLock);
        engine.fillSnapshot (out);
    }

    void resetAverage()
    {
        const juce::ScopedLock sl (engineLock);
        engine.resetAverage();
    }

    void captureSnapshot (bool useAverage)
    {
        const juce::ScopedLock sl (engineLock);
        engine.freeze (useAverage);
    }

    void clearSnapshot()
    {
        const juce::ScopedLock sl (engineLock);
        engine.clearFreeze();
    }

    bool hasSnapshot() const
    {
        const juce::ScopedLock sl (engineLock);
        return engine.hasFreeze();
    }

    // Frequency solo (set from the editor): while active, the output is replaced by a
    // band-pass of the chosen region. source: 0 = this track + sidechain, 1 = this track, 2 = sidechain
    void setSolo (bool active, float freqHz) noexcept { soloFreq.store (freqHz); soloActive.store (active); }
    void setSoloSource (int source) noexcept { soloSource.store (source); }
    void setSoloBandwidth (float octaves) noexcept { soloBwOct.store (octaves); }
    float getSoloBandwidth() const noexcept { return soloBwOct.load(); }

    float getSidechainPeak() const noexcept { return scPeak.load(); }
    float getMainPeak() const noexcept { return mainPeak.load(); }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    SampleRing mainRing, scRing;
    SpectrumEngine engine;
    mutable juce::CriticalSection engineLock;
    uint64_t lastRingPos = 0;
    AnalysisThread analysisThread { *this };

    static constexpr int chunk = 2048;
    std::array<float, chunk> mono {};
    std::array<float, chunk> zeros {};

    void processSolo (juce::AudioBuffer<float>& buffer);

    std::atomic<float> scPeak { 0.0f }, mainPeak { 0.0f };

    // frequency solo
    std::atomic<bool> soloActive { false };
    std::atomic<float> soloFreq { 1000.0f }, soloBwOct { 1.0f / 3.0f };
    std::atomic<int> soloSource { 0 };
    std::array<BandIsolator, 4> bands; // 0/1 = this track L/R, 2/3 = sidechain L/R
    double currentSampleRate = 48000.0;
    float soloGainNow = 0.0f, soloFreqNow = 1000.0f;
    bool soloWasActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RogerProcessor)
};
