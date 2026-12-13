#include "streamm/StreamWriter.h"

#include <random>

namespace streamm
{
namespace
{
    uint64_t makeToken()
    {
        std::random_device rd;
        return ((uint64_t) rd() << 32) ^ (uint64_t) rd() ^ nowNs();
    }
}

bool StreamWriter::connect (std::string& error, const char* shmName)
{
    if (isConnected()) return true;
    if (! shm.open (shmName != nullptr ? shmName : sharedMemoryName(), kSharedBytes, error))
        return false;
    const char* msg = nullptr;
    Header* h = attachHeader (shm.data(), shm.size(), &msg);
    if (h == nullptr)
    {
        error = msg != nullptr ? msg : "memoire partagee invalide";
        shm.close();
        return false;
    }
    header.store (h, std::memory_order_release);
    return true;
}

void StreamWriter::disconnect() noexcept
{
    releaseSlot();
    header.store (nullptr, std::memory_order_release);
    shm.close();
}

Slot* StreamWriter::getSlot() const noexcept
{
    Header* h = header.load (std::memory_order_acquire);
    const int i = slotIdx.load (std::memory_order_acquire);
    return (h != nullptr && i >= 0) ? &h->slots[i] : nullptr;
}

bool StreamWriter::claimSlot (const char* displayName)
{
    Header* h = header.load (std::memory_order_acquire);
    if (h == nullptr) return false;
    if (slotIdx.load() >= 0) return true;

    if (token == 0) token = makeToken();
    const uint64_t pid = currentPid();

    auto take = [&] (int i) -> bool
    {
        Slot& s = h->slots[i];
        s.ownerPid.store (pid);
        s.ownerToken.store (token);
        s.claimTimeNs.store (nowNs());
        s.name.set (displayName);
        s.streaming.store (streamingOn.load() ? 1u : 0u);
        s.sampleRate.store (0);
        s.numChannels.store (channelsInSlot);
        s.maxBlockSize.store (0);
        s.writerOverflows.store (0);
        s.lastWriteNs.store (0);
        // fresh positions: the reader resyncs on the generation change anyway
        const uint64_t w = s.writePos.load();
        s.readPos.store (w);
        s.generation.fetch_add (1, std::memory_order_acq_rel);
        s.state.store (slotActive, std::memory_order_release);
        slotIdx.store (i, std::memory_order_release);
        return true;
    };

    // 1) a free slot
    for (int i = 0; i < kMaxSlots; ++i)
    {
        uint32_t expected = slotFree;
        if (h->slots[i].state.compare_exchange_strong (expected, slotClaiming, std::memory_order_acq_rel))
            return take (i);
    }
    // 2) a slot whose owner process is gone (crash, killed DAW)
    for (int i = 0; i < kMaxSlots; ++i)
    {
        Slot& s = h->slots[i];
        const uint64_t owner = s.ownerPid.load();
        if (s.state.load() == slotActive && owner != pid && ! isProcessAlive (owner))
        {
            uint32_t expected = slotActive;
            if (s.state.compare_exchange_strong (expected, slotClaiming, std::memory_order_acq_rel))
                return take (i);
        }
    }
    return false;
}

void StreamWriter::releaseSlot() noexcept
{
    Header* h = header.load (std::memory_order_acquire);
    const int i = slotIdx.exchange (-1, std::memory_order_acq_rel);
    if (h == nullptr || i < 0) return;
    Slot& s = h->slots[i];
    if (s.ownerToken.load() != token) return;   // reclaimed by someone else meanwhile
    s.streaming.store (0);
    s.generation.fetch_add (1, std::memory_order_acq_rel);
    s.ownerToken.store (0);
    s.ownerPid.store (0);
    s.state.store (slotFree, std::memory_order_release);
}

void StreamWriter::setFormat (uint32_t sampleRate, uint32_t numChannels, uint32_t maxBlockSize) noexcept
{
    channelsInSlot = numChannels < 1 ? 1u : (numChannels > (uint32_t) kMaxChannels ? (uint32_t) kMaxChannels : numChannels);
    if (Slot* s = getSlot())
    {
        if (s->sampleRate.load() == sampleRate && s->numChannels.load() == channelsInSlot
            && s->maxBlockSize.load() == maxBlockSize)
            return;
        s->sampleRate.store (sampleRate);
        s->numChannels.store (channelsInSlot);
        s->maxBlockSize.store (maxBlockSize);
        s->generation.fetch_add (1, std::memory_order_acq_rel);
    }
}

void StreamWriter::setName (const char* displayName) noexcept
{
    if (Slot* s = getSlot()) s->name.set (displayName);
}

void StreamWriter::setStreaming (bool on) noexcept
{
    streamingOn.store (on, std::memory_order_relaxed);
    if (Slot* s = getSlot()) s->streaming.store (on ? 1u : 0u, std::memory_order_release);
}

void StreamWriter::write (const float* const* channels, int numChannels, int numFrames, float gain) noexcept
{
    if (numFrames <= 0 || ! streamingOn.load (std::memory_order_relaxed)) return;
    Slot* s = getSlot();
    if (s == nullptr) return;

    const int slotCh = (int) channelsInSlot;
    const int inCh = numChannels < slotCh ? numChannels : slotCh;
    uint64_t pos = s->writePos.load (std::memory_order_relaxed);   // single producer

    int done = 0;
    while (done < numFrames)
    {
        const int chunk = (numFrames - done) < (int) kMaxWriteChunk ? (numFrames - done) : (int) kMaxWriteChunk;
        for (int f = 0; f < chunk; ++f)
        {
            float* frame = s->data + (size_t) ((pos + (uint64_t) f) & kRingMask) * kMaxChannels;
            int c = 0;
            if (gain == 1.0f)
                for (; c < inCh; ++c) frame[c] = channels[c][done + f];
            else
                for (; c < inCh; ++c) frame[c] = channels[c][done + f] * gain;
            for (; c < slotCh; ++c)
                frame[c] = (inCh == 1 && c == 1) ? frame[0] : 0.0f;   // mono source feeds both sides
        }
        pos += (uint64_t) chunk;
        done += chunk;
        s->writePos.store (pos, std::memory_order_release);
    }
    s->lastWriteNs.store (nowNs(), std::memory_order_relaxed);
}

bool StreamWriter::engineAlive (uint64_t now) const noexcept
{
    Header* h = header.load (std::memory_order_acquire);
    if (h == nullptr) return false;
    const uint64_t hb = h->engineHeartbeatNs.load (std::memory_order_acquire);
    return hb != 0 && now >= hb ? (now - hb) < 1500000000ull : hb != 0;
}

bool StreamWriter::engineReadingThis (uint64_t now) const noexcept
{
    Header* h = header.load (std::memory_order_acquire);
    Slot* s = getSlot();
    if (h == nullptr || s == nullptr) return false;
    if (h->engineActiveSlot.load() != slotIdx.load()) return false;
    const uint64_t hb = s->readerHeartbeatNs.load (std::memory_order_acquire);
    return hb != 0 && (now < hb || now - hb < 500000000ull);
}
} // namespace streamm
