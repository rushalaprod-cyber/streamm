#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "streamm/StreamWriter.h"

#include <array>
#include <atomic>

/** streamm : inserted on the master (or any track), passes the audio through untouched and sends a copy to the
    streamm engine through shared memory. No processing is applied to the DAW signal; latency 0. */
class StreammProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    StreammProcessor();
    ~StreammProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock (juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    void updateTrackProperties (const TrackProperties&) override;

    juce::AudioProcessorValueTreeState params;

    // ---- for the editor (message thread)
    struct Meter
    {
        std::atomic<float> peak { 0.0f }, rms { 0.0f };   // since last read, linear
        std::atomic<bool> clipped { false };              // the source itself exceeded 0 dBFS
    };
    std::array<Meter, 2> meters;
    std::atomic<float> streamPeak { 0.0f };               // after the stream level

    enum class EngineState { notInstalled, starting, connected, error };
    EngineState getEngineState() const noexcept { return engineState.load(); }
    bool isBroadcasting() const noexcept;                 // engine plays this instance right now
    juce::String getConnectionError() const;
    streamm::StreamWriter& getWriter() noexcept { return writer; }
    juce::String getInstanceName() const;
    double getCurrentSampleRate() const noexcept { return currentRate.load(); }
    int getNumStreamChannels() const noexcept { return streamChannels.load(); }

    /** Where the engine is expected (installer location), or an override in STREAMM_ENGINE. */
    static juce::File engineExecutable();
    void launchEngine();

private:
    template <typename T> void process (juce::AudioBuffer<T>&);
    void timerCallback() override;
    void ensureConnected();

    streamm::StreamWriter writer;
    std::atomic<float>* streamParam = nullptr;
    std::atomic<float>* levelParam = nullptr;
    std::atomic<float>* channelsParam = nullptr;

    // audio thread state (preallocated in prepareToPlay)
    juce::AudioBuffer<float> sendBuffer;
    float currentGain = 1.0f;
    float fadeGain = 0.0f;          // 0 = stream muted, 1 = open; ramps to avoid clicks on ON / OFF
    float fadeStep = 0.0f;
    std::atomic<double> currentRate { 0.0 };
    std::atomic<int> streamChannels { 2 };

    std::atomic<EngineState> engineState { EngineState::starting };
    juce::String lastError, trackName;
    juce::CriticalSection nameLock;
    double lastLaunchMs = -1.0e9;
    int launchAttempts = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StreammProcessor)
};
