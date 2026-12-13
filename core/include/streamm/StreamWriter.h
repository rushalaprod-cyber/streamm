#pragma once

#include "streamm/Protocol.h"
#include "streamm/SharedMemory.h"

#include <atomic>
#include <string>

namespace streamm
{
/** Plugin side. One per plugin instance.
    connect / claim / release / setFormat / setName : message thread (or prepareToPlay), never the audio thread.
    write / setStreaming / status getters : real-time safe (atomics only, no lock, no allocation, no system call
    other than reading the monotonic clock). */
class StreamWriter
{
public:
    StreamWriter() = default;
    ~StreamWriter() { disconnect(); }

    /** Opens (or creates) the shared block. Safe to call repeatedly. */
    bool connect (std::string& error, const char* shmName = nullptr);
    void disconnect() noexcept;
    bool isConnected() const noexcept { return header.load (std::memory_order_acquire) != nullptr; }

    /** Takes a free slot (or one left by a crashed process). Returns false when all slots are used. */
    bool claimSlot (const char* displayName);
    void releaseSlot() noexcept;
    int slotIndex() const noexcept { return slotIdx.load (std::memory_order_acquire); }

    void setFormat (uint32_t sampleRate, uint32_t numChannels, uint32_t maxBlockSize) noexcept;
    void setName (const char* displayName) noexcept;

    /** RT safe. When off, write() does nothing and the engine stops playing this instance. */
    void setStreaming (bool on) noexcept;
    bool isStreaming() const noexcept { return streamingOn.load (std::memory_order_relaxed); }

    /** RT safe. Copies numFrames frames of up to kMaxChannels channels into the ring, times gain.
        Never blocks: if the engine is late or absent, the oldest frames are overwritten. */
    void write (const float* const* channels, int numChannels, int numFrames, float gain = 1.0f) noexcept;

    // ---- status (any thread)
    bool engineAlive (uint64_t now) const noexcept;
    /** The engine is currently playing this instance to the device. */
    bool engineReadingThis (uint64_t now) const noexcept;
    Header* getHeader() const noexcept { return header.load (std::memory_order_acquire); }
    Slot* getSlot() const noexcept;

private:
    SharedMemory shm;
    std::atomic<Header*> header { nullptr };
    std::atomic<int> slotIdx { -1 };
    std::atomic<bool> streamingOn { false };
    uint64_t token = 0;
    uint32_t channelsInSlot = 2;
};
} // namespace streamm
