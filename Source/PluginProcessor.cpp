#include "PluginProcessor.h"
#include "PluginEditor.h"

RogerProcessor::RogerProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    analysisThread.startThread (juce::Thread::Priority::low);
}

RogerProcessor::~RogerProcessor()
{
    analysisThread.stopThread (2000);
}

void AnalysisThread::run()
{
    double last = juce::Time::getMillisecondCounterHiRes();

    while (! threadShouldExit())
    {
        wait (33);

        const double now = juce::Time::getMillisecondCounterHiRes();
        const float dt = (float) ((now - last) * 0.001);
        last = now;

        owner.updateAnalysis (dt);
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout RogerProcessor::createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "slope", 1 }, "Slope",
                                                        NormalisableRange<float> (0.0f, 9.0f, 0.1f), 4.5f,
                                                        AudioParameterFloatAttributes().withLabel ("dB/oct")));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "smooth", 1 }, "Smoothing",
                                                         StringArray { "Off", "1/24 oct", "1/12 oct", "1/6 oct", "1/3 oct", "1/2 oct" }, 3));

    p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { "range", 1 }, "Range",
                                                         StringArray { "60 dB", "90 dB", "120 dB" }, 1));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "sens", 1 }, "Sensitivity",
                                                        NormalisableRange<float> (10.0f, 60.0f, 1.0f), 30.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB")));

    p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { "fall", 1 }, "Decay",
                                                        NormalisableRange<float> (5.0f, 60.0f, 1.0f), 20.0f,
                                                        AudioParameterFloatAttributes().withLabel ("dB/s")));

    return { p.begin(), p.end() };
}

void RogerProcessor::prepareToPlay (double sampleRate, int)
{
    {
        const juce::ScopedLock sl (engineLock);
        engine.prepare (sampleRate);
    }

    currentSampleRate = sampleRate;
    for (auto& b : bands)
        b.prepare (sampleRate);

    soloGainNow = 0.0f;
    soloWasActive = false;
}

bool RogerProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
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

void RogerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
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

    // Audio passes through untouched, except while the editor is soloing a frequency.
    processSolo (buffer);
}

void RogerProcessor::processSolo (juce::AudioBuffer<float>& buffer)
{
    const bool active = soloActive.load();

    if (! active && soloGainNow <= 0.0f)
    {
        soloWasActive = false;
        return;
    }

    if (active && ! soloWasActive) // solo just started
    {
        for (auto& b : bands)
            b.reset();
        soloFreqNow = soloFreq.load();
    }
    soloWasActive = active;

    auto* mainBus = getBus (true, 0);
    auto* scBus = getBus (true, 1);
    const int mainCh = juce::jmin (2, mainBus != nullptr ? mainBus->getNumberOfChannels() : 0);
    const bool scOn = scBus != nullptr && scBus->isEnabled() && scBus->getNumberOfChannels() > 0;
    const int scCh = scOn ? scBus->getNumberOfChannels() : 0;

    if (mainCh == 0)
        return;

    const int mainStart = getChannelIndexInProcessBlockBuffer (true, 0, 0);
    const int scStart = scOn ? getChannelIndexInProcessBlockBuffer (true, 1, 0) : 0;
    const int source = soloSource.load();
    const bool useMain = source != 2;
    const bool useSide = scOn && source != 1;

    // glide the centre frequency towards the target once per block, so sweeping does not click
    soloFreqNow += (soloFreq.load() - soloFreqNow) * 0.4f;
    const float bw = soloBwOct.load();
    for (auto& b : bands)
        b.setBand (soloFreqNow, bw);

    const float step = 1.0f / (0.01f * (float) currentSampleRate); // 10 ms fade in/out
    const float targetGain = active ? 1.0f : 0.0f;
    const int n = buffer.getNumSamples();

    for (int i = 0; i < n; ++i)
    {
        if (soloGainNow < targetGain)
            soloGainNow = juce::jmin (targetGain, soloGainNow + step);
        else if (soloGainNow > targetGain)
            soloGainNow = juce::jmax (targetGain, soloGainNow - step);

        for (int ch = 0; ch < mainCh; ++ch)
        {
            float* out = buffer.getWritePointer (mainStart + ch);
            const float dry = out[i];
            float wet = 0.0f;

            if (useMain)
                wet += bands[(size_t) ch].process (dry);

            if (useSide)
                wet += bands[(size_t) (2 + ch)].process (buffer.getReadPointer (scStart + juce::jmin (ch, scCh - 1))[i]);

            out[i] = dry + (wet - dry) * soloGainNow;
        }
    }
}

void RogerProcessor::updateAnalysis (float dtSeconds)
{
    static constexpr float smoothTable[] = { 0.0f, 1.0f / 24.0f, 1.0f / 12.0f, 1.0f / 6.0f, 1.0f / 3.0f, 0.5f };
    const int idx = juce::jlimit (0, 5, (int) apvts.getRawParameterValue ("smooth")->load());

    const juce::ScopedLock sl (engineLock);

    // nothing to analyse until new audio has arrived (e.g. transport stopped and the host is not running us)
    const auto pos = mainRing.position();
    if (pos == lastRingPos)
        return;
    lastRingPos = pos;

    engine.setParams (apvts.getRawParameterValue ("slope")->load(),
                      smoothTable[idx],
                      apvts.getRawParameterValue ("sens")->load(),
                      apvts.getRawParameterValue ("fall")->load());
    engine.process (mainRing, scRing, dtSeconds);
}

juce::AudioProcessorEditor* RogerProcessor::createEditor()
{
    return new RogerEditor (*this);
}

void RogerProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void RogerProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RogerProcessor();
}
