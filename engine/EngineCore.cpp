#include "EngineCore.h"

#define FR(text) juce::String::fromUTF8 (text)

namespace
{
    constexpr double kIdleQuitMs = 5.0 * 60.0 * 1000.0;   // auto-launched engine quits after 5 min without plugin
    constexpr uint64_t kLiveNs = 500000000ull;
}

EngineCore::EngineCore (bool launchedByPlugin) : autoLaunched (launchedByPlugin)
{
    juce::PropertiesFile::Options o;
    o.applicationName = "streamm Engine";
    o.filenameSuffix = ".settings";
    o.folderName = "streamm";
    o.osxLibrarySubFolder = "Application Support";
    settings = std::make_unique<juce::PropertiesFile> (o);
}

EngineCore::~EngineCore() { stop(); }

juce::StringArray EngineCore::virtualDeviceNames()
{
    // VB-CABLE (Windows / Mac), streamm Audio (BlackHole build shipped with streamm on Mac), BlackHole
    return { "streamm Audio", "CABLE Input", "VB-Audio Virtual Cable", "BlackHole" };
}

juce::String EngineCore::preferredDeviceType()
{
#if JUCE_WINDOWS
    return "Windows Audio";      // WASAPI shared mode: the format OBS / Discord see is the one set in Windows
#elif JUCE_MAC
    return "CoreAudio";
#else
    return "ALSA";
#endif
}

bool EngineCore::start (juce::String& error)
{
    std::string err;
    if (! shm.open (streamm::sharedMemoryName(), streamm::kSharedBytes, err))
    {
        error = juce::String::fromUTF8 (err.c_str());
        return false;
    }
    const char* msg = nullptr;
    header = streamm::attachHeader (shm.data(), shm.size(), &msg);
    if (header == nullptr)
    {
        error = juce::String::fromUTF8 (msg != nullptr ? msg : "memoire partagee invalide");
        shm.close();
        return false;
    }
    header->enginePid.store (streamm::currentPid());
    header->engineHeartbeatNs.store (streamm::nowNs());
    header->engineActiveSlot.store (-1);
    loadSettings();

    deviceManager.addChangeListener (this);
    deviceManager.initialise (0, 2, nullptr, false);    // opens nothing useful yet; we choose the device below
    deviceManager.closeAudioDevice();
    deviceManager.setCurrentAudioDeviceType (preferredDeviceType(), true);
    deviceManager.addAudioCallback (this);
    publishDevices();
    applyRequests (true);
    lastUseMs = juce::Time::getMillisecondCounterHiRes();
    startTimer (100);
    return true;
}

void EngineCore::stop()
{
    stopTimer();
    deviceManager.removeAudioCallback (this);
    deviceManager.closeAudioDevice();
    deviceManager.removeChangeListener (this);
    if (header != nullptr)
    {
        header->engineStatus.store (0);
        header->engineActiveSlot.store (-1);
        header->engineHeartbeatNs.store (0);
        header->enginePid.store (0);
    }
    pipeline.setSlot (-1);
    header = nullptr;
    shm.close();
}

// ------------------------------------------------------------------ settings
void EngineCore::loadSettings()
{
    if (header == nullptr || header->requestSeq.load() != 0) return;   // plugins already set something this session
    header->requestedDevice.set (settings->getValue ("device").toRawUTF8());
    header->requestedRate.store ((uint32_t) settings->getIntValue ("rate", 48000));
    header->requestedLatencyMs.store ((uint32_t) settings->getIntValue ("latencyMs", 0));
}

void EngineCore::saveSettings()
{
    if (header == nullptr) return;
    char buf[128];
    header->requestedDevice.get (buf, sizeof (buf));
    settings->setValue ("device", juce::String::fromUTF8 (buf));
    settings->setValue ("rate", (int) header->requestedRate.load());
    settings->setValue ("latencyMs", (int) header->requestedLatencyMs.load());
    settings->saveIfNeeded();
}

// ------------------------------------------------------------------ device
void EngineCore::publishDevices()
{
    if (header == nullptr) return;
    juce::StringArray names;
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        type->scanForDevices();
        names = type->getDeviceNames (false);
    }
    const int n = juce::jmin (names.size(), streamm::kMaxDevices);
    for (int i = 0; i < n; ++i) header->devices[i].set (names[i].toRawUTF8());
    header->numDevices.store ((uint32_t) n);

    virtualDeviceFound = false;
    for (auto& v : virtualDeviceNames())
        for (auto& d : names)
            if (d.containsIgnoreCase (v)) virtualDeviceFound = true;
    lastDeviceListMs = juce::Time::getMillisecondCounterHiRes();
}

juce::String EngineCore::pickDeviceName()
{
    char buf[128];
    header->requestedDevice.get (buf, sizeof (buf));
    const auto requested = juce::String::fromUTF8 (buf);
    juce::StringArray names;
    if (auto* type = deviceManager.getCurrentDeviceTypeObject()) names = type->getDeviceNames (false);
    if (requested.isNotEmpty() && names.contains (requested)) return requested;
    for (auto& v : virtualDeviceNames())
        for (auto& d : names)
            if (d.containsIgnoreCase (v)) return d;
    return {};   // never fall back to the speakers: the user would hear the session twice
}

bool EngineCore::openDevice (juce::String& error)
{
    lastOpenAttemptMs = juce::Time::getMillisecondCounterHiRes();
    const auto name = pickDeviceName();
    if (name.isEmpty())
    {
#if JUCE_WINDOWS
        error = FR ("Aucun périphérique virtuel : installer VB-CABLE (proposé par l'installateur de streamm)");
#elif JUCE_MAC
        error = FR ("Périphérique « streamm Audio » absent : relancer l'installateur de streamm");
#else
        error = FR ("Aucun périphérique virtuel trouvé");
#endif
        header->engineStatus.store (streamm::engineDeviceMissing);
        return false;
    }

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    deviceManager.getAudioDeviceSetup (setup);
    setup.outputDeviceName = name;
    setup.inputDeviceName = {};
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.useDefaultOutputChannels = true;

    // sample rate: requested one, or the session's (0), restricted to what the device accepts
    uint32_t want = header->requestedRate.load();
    if (want == 0)
    {
        const int s = header->engineActiveSlot.load();
        want = s >= 0 ? header->slots[s].sampleRate.load() : 48000u;
        if (want == 0) want = 48000;
    }
    deviceRateWanted = want;
    setup.sampleRate = want;
    setup.bufferSize = 0;
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        std::unique_ptr<juce::AudioIODevice> probe (type->createDevice (name, {}));
        if (probe != nullptr)
        {
            double best = 0;
            for (auto r : probe->getAvailableSampleRates())
                if (best <= 0 || std::abs (r - (double) want) < std::abs (best - (double) want)) best = r;
            if (best > 0) setup.sampleRate = best;
            int bestBuf = 0;
            const double tenMs = setup.sampleRate * 0.010;   // ~10 ms device blocks: robust, low CPU
            for (auto b : probe->getAvailableBufferSizes())
                if (bestBuf == 0 || std::abs (b - tenMs) < std::abs (bestBuf - tenMs)) bestBuf = b;
            setup.bufferSize = bestBuf;
        }
    }

    const auto res = deviceManager.setAudioDeviceSetup (setup, true);
    if (res.isNotEmpty() || deviceManager.getCurrentAudioDevice() == nullptr)
    {
        error = FR ("Impossible d'ouvrir « ") + name + FR (" » : ") + res;
        header->engineStatus.store (streamm::engineError);
        return false;
    }
    openedDevice = name;
    return true;
}

void EngineCore::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    const int outs = d->getActiveOutputChannels().countNumberOfSetBits();
    pipeline.prepare (header, d->getCurrentSampleRate(), d->getCurrentBufferSizeSamples() * 2, juce::jmax (1, outs));
    pipeline.setTargetLatencyMs (header != nullptr && header->requestedLatencyMs.load() > 0 ? (double) header->requestedLatencyMs.load() : 30.0);
    if (header != nullptr)
    {
        header->engineDeviceRate.store ((uint32_t) d->getCurrentSampleRate());
        header->engineDeviceBlock.store ((uint32_t) d->getCurrentBufferSizeSamples());
    }
    deviceRunning = true;
}

void EngineCore::audioDeviceStopped() { deviceRunning = false; }

void EngineCore::audioDeviceError (const juce::String& e)
{
    juce::MessageManager::callAsync ([this, e] { setMessage (FR ("Erreur du périphérique : ") + e, true); });
}

void EngineCore::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&)
{
    pipeline.process (out, numOut, numSamples);
}

void EngineCore::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // device list or state changed (cable installed / removed, sample rate changed in Windows settings...)
    publishDevices();
}

void EngineCore::setMessage (const juce::String& m, bool isError)
{
    message = m;
    if (header != nullptr)
    {
        header->engineMessage.set (m.toRawUTF8());
        if (isError) header->engineStatus.fetch_or (streamm::engineError);
    }
}

// ------------------------------------------------------------------ control
void EngineCore::applyRequests (bool force)
{
    const uint32_t seq = header->requestSeq.load (std::memory_order_acquire);
    if (! force && seq == lastRequestSeq) return;
    const bool first = lastRequestSeq == 0xffffffffu;
    lastRequestSeq = seq;
    if (! first) saveSettings();

    pipeline.setTargetLatencyMs (header->requestedLatencyMs.load() > 0 ? (double) header->requestedLatencyMs.load() : 30.0);

    // reopen when the device or the rate must change
    const auto name = pickDeviceName();
    uint32_t want = header->requestedRate.load();
    if (want == 0)
    {
        const int s = header->engineActiveSlot.load();
        want = s >= 0 ? header->slots[s].sampleRate.load() : deviceRateWanted;
    }
    auto* dev = deviceManager.getCurrentAudioDevice();
    const bool needOpen = dev == nullptr || name != openedDevice || (want != 0 && want != deviceRateWanted);
    if (needOpen)
    {
        juce::String err;
        if (openDevice (err))
        {
            auto* d = deviceManager.getCurrentAudioDevice();
            header->engineStatus.store (streamm::engineDeviceOpen);
            setMessage (FR ("Sortie : ") + d->getName() + " - " + juce::String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz", false);
        }
        else setMessage (err, true);
    }
}

void EngineCore::chooseSlot()
{
    const uint64_t now = streamm::nowNs();
    int best = -1;
    uint64_t bestSince = 0;
    for (int i = 0; i < streamm::kMaxSlots; ++i)
    {
        auto& s = header->slots[i];
        const uint64_t lw = s.lastWriteNs.load();
        const bool live = s.state.load() == streamm::slotActive && s.streaming.load() != 0 && lw != 0 && (now < lw || now - lw < kLiveNs);
        if (live && ! wasLive[i]) streamingSince[i] = now;
        wasLive[i] = live;
        if (live && streamingSince[i] >= bestSince) { best = i; bestSince = streamingSince[i]; }
    }
    const int requested = header->requestedSlot.load();
    if (requested >= 0 && requested < streamm::kMaxSlots && header->slots[requested].state.load() == streamm::slotActive)
        best = requested;
    if (best != pipeline.getSlot())
        pipeline.setSlot (best);
    header->engineActiveSlot.store (best);
}

void EngineCore::timerCallback()
{
    if (header == nullptr) return;
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    header->engineHeartbeatNs.store (streamm::nowNs(), std::memory_order_release);
    header->enginePid.store (streamm::currentPid());

    chooseSlot();
    applyRequests (false);

    // rate follows the session when "Comme la session" is chosen
    if (header->requestedRate.load() == 0)
    {
        const int s = header->engineActiveSlot.load();
        const uint32_t r = s >= 0 ? header->slots[s].sampleRate.load() : 0;
        if (r != 0 && r != deviceRateWanted) applyRequests (true);
    }

    // device lost or never opened: retry every 3 s (cable installed later, USB unplugged, sleep...)
    auto* dev = deviceManager.getCurrentAudioDevice();
    if ((dev == nullptr || ! dev->isPlaying()) && nowMs - lastOpenAttemptMs > 3000.0)
    {
        publishDevices();
        applyRequests (true);
    }
    if (nowMs - lastDeviceListMs > 5000.0) publishDevices();

    // status for the plugins
    const auto& st = pipeline.stats();
    uint32_t status = header->engineStatus.load() & ~(uint32_t) streamm::engineStreaming;
    dev = deviceManager.getCurrentAudioDevice();
    if (dev != nullptr && dev->isPlaying()) status |= streamm::engineDeviceOpen; else status &= ~(uint32_t) streamm::engineDeviceOpen;
    if (st.state.load() == streamm::StreamPipeline::playing) status |= streamm::engineStreaming;
    if (dev != nullptr && dev->isPlaying()) status &= ~(uint32_t) (streamm::engineDeviceMissing | streamm::engineError);
    header->engineStatus.store (status);
    header->engineDeviceName.set (dev != nullptr ? dev->getName().toRawUTF8() : "");
    header->engineLatencyUs.store ((uint32_t) (st.latencyMs.load() * 1000.0));
    header->engineTargetLatencyUs.store ((uint32_t) (st.targetMs.load() * 1000.0));
    header->engineUnderruns.store (st.underruns.load());
    header->engineResyncs.store (st.resyncs.load());
    header->engineDriftPpm.store ((int32_t) st.driftPpm.load());
    if (st.state.load() == streamm::StreamPipeline::unsupportedRate)
        setMessage (FR ("Fréquence de la session non prise en charge : ") + juce::String (st.sourceRate.load()) + " Hz", true);

    // auto-quit when launched by a plugin and no plugin instance exists any more
    bool anyInstance = false;
    for (int i = 0; i < streamm::kMaxSlots; ++i)
        if (header->slots[i].state.load() == streamm::slotActive && streamm::isProcessAlive (header->slots[i].ownerPid.load()))
            anyInstance = true;
    if (anyInstance) lastUseMs = nowMs;
    if (autoLaunched && nowMs - lastUseMs > kIdleQuitMs && onIdleQuit)
        onIdleQuit();
}

// ------------------------------------------------------------------ window helpers
bool EngineCore::isDeviceOpen() const
{
    auto* d = const_cast<juce::AudioDeviceManager&> (deviceManager).getCurrentAudioDevice();
    return d != nullptr && d->isPlaying();
}

juce::String EngineCore::getDeviceName() const
{
    auto* d = const_cast<juce::AudioDeviceManager&> (deviceManager).getCurrentAudioDevice();
    return d != nullptr ? d->getName() + " (" + juce::String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz, "
                              + juce::String (d->getCurrentBufferSizeSamples()) + " ech.)"
                        : FR ("aucun");
}

juce::String EngineCore::getStatusText() const
{
    const auto& st = pipeline.stats();
    juce::String s;
    switch (st.state.load())
    {
        case streamm::StreamPipeline::playing:  s = FR ("Diffusion en cours"); break;
        case streamm::StreamPipeline::waiting:  s = FR ("En attente du son du DAW"); break;
        case streamm::StreamPipeline::unsupportedRate: s = FR ("Fréquence non prise en charge"); break;
        default: s = FR ("Aucun flux actif (activer streamm dans le DAW)"); break;
    }
    s << "\n" << FR ("Latence ") << juce::String (st.latencyMs.load(), 1) << " ms (cible " << juce::String (st.targetMs.load(), 1)
      << FR (" ms), correction d'horloge ") << juce::String (st.driftPpm.load(), 0) << " ppm\n"
      << "Coupures " << (juce::int64) st.underruns.load() << ", resynchronisations " << (juce::int64) st.resyncs.load() << "\n"
      << message;
    return s;
}

juce::StringArray EngineCore::getStreamsText() const
{
    juce::StringArray out;
    if (header == nullptr) return out;
    char buf[128];
    for (int i = 0; i < streamm::kMaxSlots; ++i)
    {
        auto& s = header->slots[i];
        if (s.state.load() != streamm::slotActive) continue;
        s.name.get (buf, sizeof (buf));
        juce::String line;
        line << (header->engineActiveSlot.load() == i ? FR ("▶ ") : "   ") << (i + 1) << " - " << juce::String::fromUTF8 (buf)
             << "  " << juce::String (s.sampleRate.load() / 1000.0, 1) << " kHz " << (int) s.numChannels.load() << " voie(s)"
             << (s.streaming.load() ? "  ON" : "  off");
        out.add (line);
    }
    return out;
}
