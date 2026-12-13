#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>
#include <juce_data_structures/juce_data_structures.h>
#include "streamm/Protocol.h"
#include "streamm/SharedMemory.h"
#include "streamm/StreamPipeline.h"

/** The streamm engine: reads the plugin instances from shared memory and plays the selected one on the
    virtual audio device (VB-CABLE on Windows, "streamm Audio" on macOS) that OBS / Discord record from. */
class EngineCore : private juce::AudioIODeviceCallback,
                   private juce::Timer,
                   private juce::ChangeListener
{
public:
    explicit EngineCore (bool launchedByPlugin);
    ~EngineCore() override;

    bool start (juce::String& error);
    void stop();

    // ---- for the window (message thread)
    juce::String getStatusText() const;
    juce::String getDeviceName() const;
    juce::StringArray getStreamsText() const;
    bool isDeviceOpen() const;
    bool hasVirtualDevice() const { return virtualDeviceFound; }
    juce::AudioDeviceManager& getDeviceManager() { return deviceManager; }
    std::function<void()> onIdleQuit;            // auto-launched and unused for a long time

    /** Names that identify a virtual cable, in order of preference. */
    static juce::StringArray virtualDeviceNames();
    static juce::String preferredDeviceType();

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceError (const juce::String&) override;
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void publishDevices();
    void chooseSlot();
    void applyRequests (bool force);
    bool openDevice (juce::String& error);
    juce::String pickDeviceName();
    void setMessage (const juce::String&, bool isError);
    void loadSettings();
    void saveSettings();

    const bool autoLaunched;
    streamm::SharedMemory shm;
    streamm::Header* header = nullptr;
    juce::AudioDeviceManager deviceManager;
    streamm::StreamPipeline pipeline;
    std::unique_ptr<juce::PropertiesFile> settings;

    uint32_t lastRequestSeq = 0xffffffffu;
    juce::String openedDevice, lastError, message;
    double lastOpenAttemptMs = -1.0e9, lastUseMs = 0.0, lastDeviceListMs = -1.0e9;
    uint64_t streamingSince[streamm::kMaxSlots] {};
    bool wasLive[streamm::kMaxSlots] {};
    std::atomic<bool> deviceRunning { false };
    bool virtualDeviceFound = false;
    uint32_t deviceRateWanted = 0;

    JUCE_DECLARE_NON_COPYABLE (EngineCore)
};
