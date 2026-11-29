#include "PluginProcessor.h"
#include "PluginEditor.h"

OverlapScopeProcessor::OverlapScopeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "STATE", createLayout())
{
}

juce::AudioProcessorValueTreeState::ParameterLayout OverlapScopeProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "slope", 1 }, "Pendiente",
                                                        NormalisableRange<float> (0.0f, 9.0f, 0.1f), 4.5f,
                                                        AudioParameterFloatAttributes().withLabel ("dB/oct")));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "smooth", 1 }, "Suavizado",
                                                         StringArray { "Off", "1/24 oct", "1/12 oct", "1/6 oct", "1/3 oct", "1/2 oct" }, 3));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "range", 1 }, "Rango",
                                                         StringArray { "60 dB", "90 dB", "120 dB" }, 1));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "sens", 1 }, "Sensibilidad",
                                                        NormalisableRange<float> (10.0f, 60.0f, 1.0f), 30.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB")));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "fall", 1 }, "Caida",
                                                        NormalisableRange<float> (5.0f, 60.0f, 1.0f), 20.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB/s")));

    return { p.begin(), p.end() };
}

void OverlapScopeProcessor::prepareToPlay (double sampleRate, int)
{
    const juce::ScopedLock sl (engineLock);
    engine.prepare (sampleRate);
}

bool OverlapScopeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();

    if (mainIn != mainOut)
        return false;

    if (mainIn != juce::AudioChannelSet::mono() && mainIn != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void OverlapScopeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    // Mix a bus down to mono and push it to a ring buffer. Returns the peak.
    auto pushMono = [this] (const juce::AudioBuffer<float>& bus, SampleRing& ring) -> float
    {
        const int total = bus.getNumSamples();
        const int nch = bus.getNumChannels();
        float peak = 0.0f;
        int done = 0;

        while (done < total)
        {
            const int c = juce::jmin (chunk, total - done);

            if (nch <= 0)
            {
                ring.push (zeros.data(), c);
            }
            else
            {
                for (int i = 0; i < c; ++i)
                {
                    float s = 0.0f;
                    for (int ch = 0; ch < nch; ++ch)
                        s += bus.getReadPointer (ch)[done + i];

                    s /= (float) nch;
                    mono[(size_t) i] = s;
                    peak = juce::jmax (peak, std::abs (s));
                }

                ring.push (mono.data(), c);
            }

            done += c;
        }

        return peak;
    };

    {
        auto mainBus = getBusBuffer (buffer, true, 0);
        const float p = pushMono (mainBus, mainRing);
        mainPeak.store (juce::jmax (p, mainPeak.load() * 0.9f));
    }

    auto* sc = getBus (true, 1);

    if (sc != nullptr && sc->isEnabled() && sc->getNumberOfChannels() > 0)
    {
        auto scBus = getBusBuffer (buffer, true, 1);
        const float p = pushMono (scBus, scRing);
        scPeak.store (juce::jmax (p, scPeak.load() * 0.9f));
    }
    else
    {
        int left = buffer.getNumSamples();
        while (left > 0)
        {
            const int c = juce::jmin (chunk, left);
            scRing.push (zeros.data(), c);
            left -= c;
        }
        scPeak.store (0.0f);
    }

    // Audio passes through untouched.
}

void OverlapScopeProcessor::updateAnalysis (float dtSeconds)
{
    static constexpr float smoothTable[] = { 0.0f, 1.0f / 24.0f, 1.0f / 12.0f, 1.0f / 6.0f, 1.0f / 3.0f, 0.5f };
    const int idx = juce::jlimit (0, 5, (int) apvts.getRawParameterValue ("smooth")->load());

    const juce::ScopedLock sl (engineLock);
    engine.setParams (apvts.getRawParameterValue ("slope")->load(),
                      smoothTable[idx],
                      apvts.getRawParameterValue ("sens")->load(),
                      apvts.getRawParameterValue ("fall")->load());
    engine.process (mainRing, scRing, dtSeconds);
}

juce::AudioProcessorEditor* OverlapScopeProcessor::createEditor()
{
    return new OverlapScopeEditor (*this);
}

void OverlapScopeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void OverlapScopeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new OverlapScopeProcessor();
}
