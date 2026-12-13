#pragma once

#include "streamm/Protocol.h"
#include "streamm/Resampler.h"

#include <array>
#include <atomic>
#include <vector>

namespace streamm
{
/** Copies frames [pos, pos + numFrames) of a slot ring into dst (interleaved, outChannels per frame).
    Stream channels beyond the slot's count are zero; a mono stream is copied to every output channel.
    Returns false if the writer may have overwritten part of the range during the copy (reader too late). */
bool readRing (const Slot& slot, uint64_t pos, int numFrames, float* dst, int outChannels, int slotChannels) noexcept;

/** Engine side, runs in the output device callback. Pulls the selected slot, converts the session rate to the
    device rate and keeps the buffering at the target by adjusting the conversion ratio (independent clocks).
    prepare() allocates (message thread, device stopped); everything else is real-time safe. */
class StreamPipeline
{
public:
    enum State : int { idle = 0, waiting = 1, playing = 2, unsupportedRate = 3 };

    void prepare (Header* header, double deviceRate, int maxDeviceBlock, int outChannels);
    void release();

    void setSlot (int slotIndex) noexcept { requestedSlot.store (slotIndex, std::memory_order_release); }
    int getSlot() const noexcept { return requestedSlot.load (std::memory_order_acquire); }
    void setTargetLatencyMs (double ms) noexcept { userTargetMs.store (ms, std::memory_order_relaxed); }

    /** Fills numFrames frames of every output channel (silence when there is nothing to play). */
    void process (float* const* out, int numOutChannels, int numFrames) noexcept;

    struct Stats
    {
        std::atomic<int> state { idle };
        std::atomic<int> playingSlot { -1 };
        std::atomic<uint32_t> sourceRate { 0 };
        std::atomic<double> latencyMs { 0.0 };      // buffered audio between the plugin and the device
        std::atomic<double> targetMs { 0.0 };
        std::atomic<double> driftPpm { 0.0 };
        std::atomic<uint64_t> underruns { 0 };
        std::atomic<uint64_t> resyncs { 0 };
        std::atomic<uint64_t> framesOut { 0 };
        std::atomic<float> peak[2] {};              // device output peak since last read (UI)
    };
    const Stats& stats() const noexcept { return st; }
    Stats& stats() noexcept { return st; }

    static constexpr std::array<uint32_t, 8> supportedRates { 32000, 44100, 48000, 64000, 88200, 96000, 176400, 192000 };

private:
    Resampler* resamplerFor (uint32_t rate) noexcept;
    void restart (uint64_t writePos, double targetFrames) noexcept;

    Header* header = nullptr;
    double deviceRate = 48000.0;
    int maxBlock = 512, outCh = 2;
    std::vector<Resampler> resamplers;           // one per supported rate
    std::vector<float> scratch;                  // interleaved transfer buffer
    std::vector<float*> outPtrs;

    std::atomic<int> requestedSlot { -1 };
    std::atomic<double> userTargetMs { 30.0 };

    // audio-thread state
    int curSlot = -1;
    uint32_t curGen = 0, curRate = 0, curChannels = 0;
    Resampler* rs = nullptr;
    int state = idle;
    uint64_t readPos = 0;
    double emaFill = 0.0, emaFill2 = 0.0, integral = 0.0, factor = 1.0;
    bool emaInit = false;
    double playSeconds = 0.0, lockedTarget = -1.0, lastTargetFrames = 0.0, fillSum = 0.0, fillTime = 0.0;
    int fadeInLeft = 0, fadeLen = 1;
    Stats st;
};
} // namespace streamm
