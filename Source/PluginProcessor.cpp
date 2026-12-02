#include "PluginProcessor.h"
#include "PluginEditor.h"

auto RogerProcessor::makeBuses() -> BusesProperties
{
    auto b = BusesProperties()
                 .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                 .withOutput ("Output", juce::AudioChannelSet::stereo(), true);

    for (int k = 0; k < kNumSources; ++k)
        b = b.withInput ("Sidechain " + juce::String (k + 1), juce::AudioChannelSet::stereo(), false);

    return b;
}

RogerProcessor::RogerProcessor()
    : AudioProcessor (makeBuses()),
      apvts (*this, nullptr, "STATE", createLayout())
{
    for (int k = 0; k < kNumSources; ++k)
    {
        scPeak[(size_t) k].store (0.0f);
        scEnabled[(size_t) k].store (false);
    }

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
        for (auto& e : engines)
            e.prepare (sampleRate);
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

    for (int k = 1; k < layouts.inputBuses.size(); ++k)
    {
        const auto sc = layouts.getChannelSet (true, k);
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

    for (int k = 0; k < kNumSources; ++k)
    {
        auto* sc = getBus (true, 1 + k);
        const bool on = sc != nullptr && sc->isEnabled() && sc->getNumberOfChannels() > 0;
        scEnabled[(size_t) k].store (on);

        if (on)
        {
            auto scBus = getBusBuffer (buffer, true, 1 + k);
            const float p = pushMono (scBus, scRings[(size_t) k]);
            scPeak[(size_t) k].store (juce::jmax (p, scPeak[(size_t) k].load() * 0.9f));
        }
        else
        {
            int left = buffer.getNumSamples();
            while (left > 0)
            {
                const int c = juce::jmin (chunk, left);
                scRings[(size_t) k].push (zeros.data(), c);
                left -= c;
            }
            scPeak[(size_t) k].store (0.0f);
        }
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
    const int mainCh = juce::jmin (2, mainBus != nullptr ? mainBus->getNumberOfChannels() : 0);
    if (mainCh == 0)
        return;

    const int mainStart = getChannelIndexInProcessBlockBuffer (true, 0, 0);

    // which sources to listen to (see setSoloSource)
    const int source = soloSource.load();
    bool useMain = true;
    std::array<bool, kNumSources> wanted {};

    if (source == 0)                          { wanted.fill (true); }
    else if (source == 1)                     { }
    else if (source == 2)                     { useMain = false; wanted.fill (true); }
    else if (source >= 10 && source < 10 + kNumSources) { wanted[(size_t) (source - 10)] = true; }
    else if (source >= 20 && source < 20 + kNumSources) { useMain = false; wanted[(size_t) (source - 20)] = true; }

    std::array<bool, kNumSources> useSide {};
    std::array<int, kNumSources> scCh {}, scStart {};
    for (int k = 0; k < kNumSources; ++k)
    {
        auto* sc = getBus (true, 1 + k);
        const bool on = sc != nullptr && sc->isEnabled() && sc->getNumberOfChannels() > 0;
        useSide[(size_t) k] = on && wanted[(size_t) k];
        scCh[(size_t) k] = on ? sc->getNumberOfChannels() : 0;
        scStart[(size_t) k] = on ? getChannelIndexInProcessBlockBuffer (true, 1 + k, 0) : 0;
    }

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

            for (int k = 0; k < kNumSources; ++k)
                if (useSide[(size_t) k])
                {
                    const float x = buffer.getReadPointer (scStart[(size_t) k] + juce::jmin (ch, scCh[(size_t) k] - 1))[i];
                    wet += bands[(size_t) (2 + 2 * k + ch)].process (x);
                }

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

    const float slopeDb = apvts.getRawParameterValue ("slope")->load();
    const float sensDb = apvts.getRawParameterValue ("sens")->load();
    const float fallDb = apvts.getRawParameterValue ("fall")->load();

    for (int k = 0; k < kNumSources; ++k)
    {
        // source 1 is always analysed (it also provides the spectrum of this track);
        // the others only while the host has that sidechain input enabled
        if (k > 0 && ! scEnabled[(size_t) k].load())
            continue;

        engines[(size_t) k].setParams (slopeDb, smoothTable[idx], sensDb, fallDb);
        engines[(size_t) k].process (mainRing, scRings[(size_t) k], dtSeconds);
    }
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
