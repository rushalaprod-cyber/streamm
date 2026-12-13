#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout l;
        l.add (std::make_unique<AudioParameterBool> (ParameterID { "stream", 1 }, "Streaming", false));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Niveau du stream",
                                                      NormalisableRange<float> (-60.0f, 12.0f, 0.1f, 2.0f), 0.0f,
                                                      AudioParameterFloatAttributes().withLabel ("dB")));
        l.add (std::make_unique<AudioParameterChoice> (ParameterID { "channels", 1 }, "Canaux du stream",
                                                       StringArray { "Stereo", "Toutes les voies du bus" }, 0));
        return l;
    }
}

StreammProcessor::StreammProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "streamm", createLayout())
{
    streamParam = params.getRawParameterValue ("stream");
    levelParam = params.getRawParameterValue ("level");
    channelsParam = params.getRawParameterValue ("channels");
    ensureConnected();
    startTimer (250);
}

StreammProcessor::~StreammProcessor()
{
    stopTimer();
    writer.disconnect();
}

void StreammProcessor::ensureConnected()
{
    if (! writer.isConnected())
    {
        std::string err;
        if (! writer.connect (err))
        {
            lastError = juce::String::fromUTF8 (err.c_str());
            engineState = EngineState::error;
            return;
        }
    }
    if (writer.slotIndex() < 0)
    {
        if (! writer.claimSlot (getInstanceName().toRawUTF8()))
        {
            lastError = "Trop d'instances de streamm ouvertes (16 maximum)";
            return;
        }
        lastError.clear();
        const auto layout = getBusesLayout();
        const int busCh = juce::jmax (1, layout.getMainInputChannels());
        const int ch = *channelsParam > 0.5f ? juce::jmin (busCh, streamm::kMaxChannels) : juce::jmin (busCh, 2);
        streamChannels = ch;
        if (currentRate.load() > 0)
            writer.setFormat ((uint32_t) std::lround (currentRate.load()), (uint32_t) ch, (uint32_t) juce::jmax (1, getBlockSize()));
    }
}

juce::String StreammProcessor::getInstanceName() const
{
    const juce::ScopedLock sl (nameLock);
    juce::String host = juce::PluginHostType().getHostDescription();
    if (trackName.isNotEmpty()) return trackName + " (" + host + ")";
    return "streamm - " + host;
}

void StreammProcessor::updateTrackProperties (const TrackProperties& props)
{
    {
        const juce::ScopedLock sl (nameLock);
        trackName = props.name.value_or (juce::String());
    }
    // the shared name is a sequence-locked text: safe from whatever thread the host uses here
    writer.setName (getInstanceName().toRawUTF8());
}

bool StreammProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out || in.isDisabled()) return false;
    return in.size() >= 1 && in.size() <= streamm::kMaxChannels;
}

void StreammProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentRate = sampleRate;
    const int busCh = juce::jmax (1, getTotalNumInputChannels());
    sendBuffer.setSize (streamm::kMaxChannels, juce::jmax (samplesPerBlock, 32) * 2, false, true, true);
    {
        const float lvl = std::round (levelParam->load() * 10.0f) / 10.0f;
        currentGain = lvl <= -59.9f ? 0.0f : (juce::exactlyEqual (lvl, 0.0f) ? 1.0f : juce::Decibels::decibelsToGain (lvl));
    }
    fadeStep = (float) (1.0 / (0.010 * sampleRate));   // 10 ms on / off ramps
    const int ch = *channelsParam > 0.5f ? juce::jmin (busCh, streamm::kMaxChannels) : juce::jmin (busCh, 2);
    streamChannels = ch;
    ensureConnected();
    writer.setFormat ((uint32_t) std::lround (sampleRate), (uint32_t) ch, (uint32_t) juce::jmax (1, samplesPerBlock));
}

void StreammProcessor::releaseResources() {}

void StreammProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) { process (b); }
void StreammProcessor::processBlock (juce::AudioBuffer<double>& b, juce::MidiBuffer&) { process (b); }

template <typename T>
void StreammProcessor::process (juce::AudioBuffer<T>& buffer)
{
    juce::ScopedNoDenormals noDenormals;
    // The DAW signal is left exactly as it is (in-place buffer, nothing written back).
    const int n = buffer.getNumSamples();
    const int numCh = juce::jmin (getTotalNumInputChannels(), buffer.getNumChannels());
    if (n <= 0 || numCh <= 0) return;

    // ---- meters (first two channels)
    for (int c = 0; c < juce::jmin (2, numCh); ++c)
    {
        const T* x = buffer.getReadPointer (c);
        T pk = 0, sum = 0;
        for (int i = 0; i < n; ++i)
        {
            const T a = std::abs (x[i]);
            pk = juce::jmax (pk, a);
            sum += x[i] * x[i];
        }
        auto& m = meters[(size_t) c];
        if ((float) pk > m.peak.load (std::memory_order_relaxed)) m.peak.store ((float) pk, std::memory_order_relaxed);
        const float r = (float) std::sqrt (sum / (T) n);
        if (r > m.rms.load (std::memory_order_relaxed)) m.rms.store (r, std::memory_order_relaxed);
        if (pk > (T) 1) m.clipped.store (true, std::memory_order_relaxed);
    }
    if (numCh == 1)
    {
        meters[1].peak.store (meters[0].peak.load (std::memory_order_relaxed), std::memory_order_relaxed);
        meters[1].rms.store (meters[0].rms.load (std::memory_order_relaxed), std::memory_order_relaxed);
    }

    // ---- stream
    const bool want = streamParam->load (std::memory_order_relaxed) > 0.5f;
    if (want && ! writer.isStreaming())
        writer.setStreaming (true);
    if (! writer.isStreaming()) return;

    const int busCh = numCh;
    const int ch = channelsParam->load (std::memory_order_relaxed) > 0.5f ? juce::jmin (busCh, streamm::kMaxChannels)
                                                                         : juce::jmin (busCh, 2);
    if (ch != streamChannels.load (std::memory_order_relaxed))
    {
        streamChannels.store (ch, std::memory_order_relaxed);
        writer.setFormat ((uint32_t) std::lround (currentRate.load()), (uint32_t) ch, (uint32_t) juce::jmax (1, getBlockSize()));
    }

    // snapped to the 0.1 dB grid: the host's normalised round trip must not turn 0 dB into -0.02 dB
    const float lvl = std::round (levelParam->load (std::memory_order_relaxed) * 10.0f) / 10.0f;
    const float targetGain = lvl <= -59.9f ? 0.0f : (juce::exactlyEqual (lvl, 0.0f) ? 1.0f : juce::Decibels::decibelsToGain (lvl));
    const float fadeTarget = want ? 1.0f : 0.0f;
    const float gainStep = (targetGain - currentGain) / (float) n;

    int done = 0;
    float pk = 0.0f;
    const int cap = sendBuffer.getNumSamples();
    while (done < n)
    {
        const int len = juce::jmin (cap, n - done);
        for (int c = 0; c < ch; ++c)
        {
            const T* x = buffer.getReadPointer (c, done);
            float* y = sendBuffer.getWritePointer (c);
            float g = currentGain, f = fadeGain;
            for (int i = 0; i < len; ++i)
            {
                g += gainStep;
                if (f < fadeTarget) f = juce::jmin (fadeTarget, f + fadeStep);
                else if (f > fadeTarget) f = juce::jmax (fadeTarget, f - fadeStep);
                y[i] = (float) x[i] * g * f;     // exact copy when g = f = 1 (no clipping, no limiting)
                pk = juce::jmax (pk, std::abs (y[i]));
            }
            if (c == ch - 1) { currentGain = g; fadeGain = f; }
        }
        writer.write (sendBuffer.getArrayOfReadPointers(), ch, len);
        done += len;
    }
    currentGain = targetGain;
    if (pk > streamPeak.load (std::memory_order_relaxed)) streamPeak.store (pk, std::memory_order_relaxed);

    if (! want && fadeGain <= 0.0f)
        writer.setStreaming (false);   // the fade-out has been sent: stop
}

bool StreammProcessor::isBroadcasting() const noexcept
{
    return writer.engineReadingThis (streamm::nowNs());
}

juce::String StreammProcessor::getConnectionError() const { return lastError; }

juce::File StreammProcessor::engineExecutable()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("STREAMM_ENGINE", {});
    if (env.isNotEmpty()) return juce::File (env);
#if JUCE_WINDOWS
    return juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
               .getChildFile ("streamm").getChildFile ("streamm Engine.exe");
#elif JUCE_MAC
    return juce::File ("/Applications/streamm Engine.app");
#else
    return juce::File ("/usr/local/bin/streamm-engine");
#endif
}

void StreammProcessor::launchEngine()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastLaunchMs < 8000.0) return;          // give it time to start, never spam
    lastLaunchMs = now;
    const auto exe = engineExecutable();
    if (! exe.exists())
    {
        engineState = EngineState::notInstalled;
        lastError = "Moteur streamm introuvable (" + exe.getFullPathName() + ") : lancer l'installateur";
        return;
    }
    ++launchAttempts;
    engineState = EngineState::starting;
    exe.startAsProcess ("--auto");
}

void StreammProcessor::timerCallback()
{
    ensureConnected();
    if (! writer.isConnected()) return;
    const uint64_t now = streamm::nowNs();
    if (writer.engineAlive (now))
    {
        engineState = EngineState::connected;
        launchAttempts = 0;
        if (lastError.startsWith ("Moteur")) lastError.clear();
        return;
    }
    const bool wanted = streamParam->load() > 0.5f || getActiveEditor() != nullptr;
    if (wanted) launchEngine();
    if (engineState.load() == EngineState::connected) engineState = EngineState::starting;
    if (! engineExecutable().exists()) engineState = EngineState::notInstalled;
}

void StreammProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = params.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void StreammProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (params.state.getType()))
            params.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StreammProcessor(); }
