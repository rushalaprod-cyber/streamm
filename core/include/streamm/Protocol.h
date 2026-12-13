#pragma once

// streamm : layout of the shared memory block between the plugin instances (writers) and the engine (reader).
// Everything here is plain data + lock-free atomics: no pointer, no lock, no allocation. The block is created
// by whichever process opens it first (plugin or engine) and is never resized.

#include <atomic>
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace streamm
{
constexpr uint32_t kMagic           = 0x4d525453u;   // "STRM"
constexpr uint32_t kProtocolVersion = 1;
constexpr int      kMaxSlots        = 16;           // simultaneous plugin instances
constexpr int      kMaxChannels     = 8;            // per stream (stereo .. 7.1)
constexpr uint32_t kRingFrames      = 32768;        // per slot ring (power of two): 0.68 s @ 48 kHz, 0.17 s @ 192 kHz
constexpr uint32_t kRingMask        = kRingFrames - 1;
constexpr uint32_t kMaxWriteChunk   = 4096;         // writer publishes at least every 4096 frames
constexpr uint32_t kReadGuard       = kMaxWriteChunk + 64;   // frames the reader keeps away from the writer
constexpr int      kTextWords       = 16;           // 128 bytes of text per field
constexpr int      kMaxDevices      = 24;

static_assert ((kRingFrames & kRingMask) == 0, "ring size must be a power of two");
static_assert (std::atomic<uint64_t>::is_always_lock_free, "64-bit atomics must be lock-free");
static_assert (std::atomic<uint32_t>::is_always_lock_free, "32-bit atomics must be lock-free");

/** Short text shared between processes, protected by a sequence lock (never blocks the reader for long,
    never blocks the writer). Max 127 UTF-8 bytes. Not for the audio thread of the writer side. */
struct SharedText
{
    std::atomic<uint32_t> seq;
    std::atomic<uint64_t> words[kTextWords];

    void set (const char* text) noexcept
    {
        char buf[kTextWords * 8] = {};
        if (text != nullptr)
        {
            size_t n = 0;
            while (n < sizeof (buf) - 1 && text[n] != 0) ++n;
            while (n > 0 && (((unsigned char) text[n] & 0xc0u) == 0x80u) && text[n] != 0) --n;  // never cut a UTF-8 character
            std::memcpy (buf, text, n);
        }
        seq.fetch_add (1, std::memory_order_acq_rel);            // odd: writing
        for (int i = 0; i < kTextWords; ++i)
        {
            uint64_t w; std::memcpy (&w, buf + i * 8, 8);
            words[i].store (w, std::memory_order_relaxed);
        }
        seq.fetch_add (1, std::memory_order_release);            // even: stable
    }

    /** Copies the text into out (size >= 128). Returns false if it kept changing. */
    bool get (char* out, size_t outSize) const noexcept
    {
        char buf[kTextWords * 8];
        for (int attempt = 0; attempt < 64; ++attempt)
        {
            const uint32_t s1 = seq.load (std::memory_order_acquire);
            if (s1 & 1u) continue;
            for (int i = 0; i < kTextWords; ++i)
            {
                const uint64_t w = words[i].load (std::memory_order_relaxed);
                std::memcpy (buf + i * 8, &w, 8);
            }
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq.load (std::memory_order_relaxed) == s1)
            {
                buf[sizeof (buf) - 1] = 0;
                std::strncpy (out, buf, outSize - 1);
                out[outSize - 1] = 0;
                return true;
            }
        }
        if (outSize > 0) out[0] = 0;
        return false;
    }
};

enum SlotState : uint32_t
{
    slotFree     = 0,
    slotClaiming = 1,
    slotActive   = 2
};

/** One plugin instance = one slot = one single-producer / single-consumer ring of interleaved float frames
    (fixed stride kMaxChannels). Only the owning plugin writes data / writePos; only the engine writes readPos. */
struct alignas (64) Slot
{
    std::atomic<uint32_t> state;          // SlotState
    std::atomic<uint32_t> generation;     // bumped on every claim and format change
    std::atomic<uint64_t> ownerPid;
    std::atomic<uint64_t> ownerToken;     // unique per instance
    std::atomic<uint64_t> claimTimeNs;    // monotonic time of the claim
    std::atomic<uint32_t> sampleRate;
    std::atomic<uint32_t> numChannels;
    std::atomic<uint32_t> maxBlockSize;
    std::atomic<uint32_t> streaming;      // 1 = the user switched streaming on
    std::atomic<uint64_t> lastWriteNs;    // monotonic time of the last published block
    std::atomic<uint64_t> writerOverflows;// blocks larger than the ring (should stay 0)
    SharedText            name;           // shown in the engine (track / instance name)

    alignas (64) std::atomic<uint64_t> writePos;      // total frames written (monotonic)
    alignas (64) std::atomic<uint64_t> readPos;       // total frames consumed by the engine
    std::atomic<uint64_t> readerHeartbeatNs;          // engine is consuming this slot

    alignas (64) float data[kRingFrames * kMaxChannels];
};

enum EngineStatusFlags : uint32_t
{
    engineDeviceOpen    = 1u << 0,
    engineDeviceMissing = 1u << 1,    // no virtual device found
    engineError         = 1u << 2,
    engineStreaming     = 1u << 3     // a slot is currently being played to the device
};

struct alignas (64) Header
{
    std::atomic<uint32_t> initState;      // 0 = blank, 1 = initialising, 2 = ready
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> version;
    std::atomic<uint32_t> numSlots;
    std::atomic<uint32_t> ringFrames;
    std::atomic<uint32_t> maxChannels;
    std::atomic<uint64_t> totalBytes;

    // ---- engine -> plugins
    alignas (64) std::atomic<uint64_t> enginePid;
    std::atomic<uint64_t> engineHeartbeatNs;
    std::atomic<uint32_t> engineStatus;           // EngineStatusFlags
    std::atomic<int32_t>  engineActiveSlot;       // slot currently sent to the device, -1 = none
    std::atomic<uint32_t> engineDeviceRate;
    std::atomic<uint32_t> engineDeviceBlock;
    std::atomic<uint32_t> engineLatencyUs;        // measured buffered latency of the active stream
    std::atomic<uint32_t> engineTargetLatencyUs;
    std::atomic<uint64_t> engineUnderruns;
    std::atomic<uint64_t> engineResyncs;
    std::atomic<int32_t>  engineDriftPpm;         // clock correction currently applied
    SharedText            engineDeviceName;
    SharedText            engineMessage;          // last error / info, human readable (French)
    std::atomic<uint32_t> numDevices;
    SharedText            devices[kMaxDevices];   // output devices the engine can use

    // ---- plugins -> engine (settings shared by all instances, last writer wins)
    alignas (64) std::atomic<uint32_t> requestSeq;    // bumped after any field below changed
    SharedText            requestedDevice;            // empty = automatic (virtual device)
    std::atomic<uint32_t> requestedRate;              // 0 = same as the session, else Hz (default 48000)
    std::atomic<uint32_t> requestedLatencyMs;         // target buffering (0 = default)
    std::atomic<int32_t>  requestedSlot;              // -1 = automatic (last instance switched on)

    Slot slots[kMaxSlots];
};

constexpr size_t kSharedBytes = sizeof (Header);

/** Monotonic nanoseconds, system wide (comparable between processes). Lock-free, RT safe. */
uint64_t nowNs() noexcept;

/** Process helpers (not for the audio thread). */
uint64_t currentPid() noexcept;
bool isProcessAlive (uint64_t pid) noexcept;

/** Name of the shared memory object for this protocol version. */
const char* sharedMemoryName() noexcept;

/** Initialises a freshly mapped block if needed and checks it. Returns nullptr + message if incompatible. */
Header* attachHeader (void* memory, size_t bytes, const char** error) noexcept;

} // namespace streamm
