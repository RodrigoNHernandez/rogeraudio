#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "SpectrumEngine.h"

// Pass-through analyser: audio is never modified. Input 0 = this track,
// input 1 = sidechain (the track chosen in the host).
class OverlapScopeProcessor : public juce::AudioProcessor
{
public:
    OverlapScopeProcessor();
    ~OverlapScopeProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OverlapScope"; }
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
    void updateAnalysis (float dtSeconds);
    const SpectrumEngine& getEngine() const noexcept { return engine; }

    float getSidechainPeak() const noexcept { return scPeak.load(); }
    float getMainPeak() const noexcept { return mainPeak.load(); }

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    SampleRing mainRing, scRing;
    SpectrumEngine engine;
    juce::CriticalSection engineLock;

    static constexpr int chunk = 2048;
    std::array<float, chunk> mono {};
    std::array<float, chunk> zeros {};

    std::atomic<float> scPeak { 0.0f }, mainPeak { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OverlapScopeProcessor)
};
