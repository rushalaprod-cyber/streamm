#include "streamm/StreamPipeline.h"

#include <algorithm>
#include <cmath>

namespace streamm
{
namespace
{
    constexpr uint64_t kStaleNs = 250000000ull;     // no write for 250 ms = the DAW stopped processing
    constexpr double kMaxCorrection = 0.005;        // +-0.5 % (real clocks drift < 0.01 %)
    constexpr double kKp = 0.05;                    // 1/s : 10 ms of error -> 500 ppm (0.9 cent), settles in ~1 min
    constexpr double kKi = kKp * kKp / 4.0;         // critically damped
    constexpr double kEmaSeconds = 1.0;             // two cascaded 1 s smoothers: the block sawtooth must not
                                                    // modulate the pitch (ripple < 1 ppm -> sidebands < -100 dB)
}

bool readRing (const Slot& slot, uint64_t pos, int numFrames, float* dst, int outChannels, int slotChannels) noexcept
{
    const int copyCh = std::min (outChannels, std::max (1, slotChannels));
    for (int f = 0; f < numFrames; ++f)
    {
        const float* frame = slot.data + (size_t) ((pos + (uint64_t) f) & kRingMask) * kMaxChannels;
        float* o = dst + (size_t) f * (size_t) outChannels;
        if (slotChannels == 1)
            for (int c = 0; c < outChannels; ++c) o[c] = frame[0];
        else
        {
            int c = 0;
            for (; c < copyCh; ++c) o[c] = frame[c];
            for (; c < outChannels; ++c) o[c] = 0.0f;
        }
    }
    std::atomic_thread_fence (std::memory_order_acquire);
    const uint64_t w = slot.writePos.load (std::memory_order_acquire);
    // the writer may be filling up to kMaxWriteChunk frames past w: they overwrite [w + chunk - K, ...)
    return w + kReadGuard <= pos + kRingFrames;
}

void StreamPipeline::prepare (Header* h, double rate, int maxDeviceBlock, int numOut)
{
    header = h;
    deviceRate = rate;
    maxBlock = std::max (16, maxDeviceBlock);
    outCh = std::max (1, std::min (numOut, kMaxChannels));
    resamplers.clear();
    resamplers.resize (supportedRates.size());
    for (size_t i = 0; i < supportedRates.size(); ++i)
        resamplers[i].prepare ((double) supportedRates[i], deviceRate, outCh, maxBlock);
    size_t maxIn = 0;
    for (auto& r : resamplers)
        maxIn = std::max (maxIn, (size_t) r.inputNeeded (maxBlock, r.nominalStep() * 1.02) + 16);
    scratch.assign (maxIn * (size_t) outCh, 0.0f);
    outPtrs.assign ((size_t) kMaxChannels, nullptr);
    curSlot = -1; curGen = 0; curRate = 0; rs = nullptr; state = idle;
    st.state.store (idle);
    st.playingSlot.store (-1);
}

void StreamPipeline::release()
{
    rs = nullptr;
    resamplers.clear();
    scratch.clear();
}

Resampler* StreamPipeline::resamplerFor (uint32_t rate) noexcept
{
    for (size_t i = 0; i < supportedRates.size(); ++i)
        if (supportedRates[i] == rate && i < resamplers.size()) return &resamplers[i];
    return nullptr;
}

void StreamPipeline::restart (uint64_t writePos, double targetFrames) noexcept
{
    readPos = writePos - (uint64_t) std::llround (targetFrames);
    rs->reset();
    emaInit = false;
    integral = 0.0;
    factor = 1.0;
    playSeconds = 0.0;
    lockedTarget = -1.0;
    fillSum = fillTime = 0.0;
    fadeLen = std::max (1, (int) (deviceRate * 0.005));   // 5 ms fade-in after every (re)start
    fadeInLeft = fadeLen;
    state = playing;
}

void StreamPipeline::process (float* const* out, int numOut, int numFrames) noexcept
{
    auto silence = [&]
    {
        for (int c = 0; c < numOut; ++c) std::fill (out[c], out[c] + numFrames, 0.0f);
    };

    if (header == nullptr || numFrames <= 0 || resamplers.empty())
    {
        silence();
        return;
    }
    numFrames = std::min (numFrames, maxBlock);   // the device never exceeds the size given to prepare()

    const int slotIndex = requestedSlot.load (std::memory_order_acquire);
    if (slotIndex < 0 || slotIndex >= kMaxSlots)
    {
        state = idle; curSlot = -1;
        st.state.store (idle, std::memory_order_relaxed);
        st.playingSlot.store (-1, std::memory_order_relaxed);
        silence();
        return;
    }

    Slot& s = header->slots[slotIndex];
    const uint32_t gen = s.generation.load (std::memory_order_acquire);
    const uint32_t rate = s.sampleRate.load (std::memory_order_relaxed);
    const uint32_t chans = s.numChannels.load (std::memory_order_relaxed);
    if (slotIndex != curSlot || gen != curGen || rate != curRate || chans != curChannels)
    {
        curSlot = slotIndex; curGen = gen; curRate = rate; curChannels = chans;
        rs = resamplerFor (rate);
        state = rs != nullptr ? waiting : (rate == 0 ? idle : unsupportedRate);
        st.sourceRate.store (rate, std::memory_order_relaxed);
    }
    if (rs == nullptr)
    {
        st.state.store (state, std::memory_order_relaxed);
        silence();
        return;
    }

    const uint64_t now = nowNs();
    const uint64_t lastWrite = s.lastWriteNs.load (std::memory_order_relaxed);
    const bool live = s.state.load (std::memory_order_acquire) == slotActive
                   && s.streaming.load (std::memory_order_acquire) != 0
                   && lastWrite != 0 && (now < lastWrite || now - lastWrite < kStaleNs);
    if (! live)
    {
        state = waiting;
        st.state.store (waiting, std::memory_order_relaxed);
        st.playingSlot.store (-1, std::memory_order_relaxed);
        silence();
        return;
    }

    const double srcRate = (double) rate;
    const uint32_t dawBlock = s.maxBlockSize.load (std::memory_order_relaxed);
    // never aim below what the two block sizes need, whatever the user asked
    const double minTargetFrames = 1.5 * (double) dawBlock + 1.5 * (double) numFrames * rs->nominalStep() + 0.003 * srcRate;
    double targetFrames = std::max (userTargetMs.load (std::memory_order_relaxed) * 0.001 * srcRate, minTargetFrames);
    targetFrames = std::min (targetFrames, (double) (kRingFrames - kReadGuard) * 0.5);
    st.targetMs.store ((lockedTarget > 0.0 ? lockedTarget : targetFrames) * 1000.0 / srcRate, std::memory_order_relaxed);

    const uint64_t w = s.writePos.load (std::memory_order_acquire);

    if (state == waiting)
    {
        // a (re)start happens just after a DAW block landed: start half a block deeper so that the MEAN
        // buffering over the block cycle equals the target
        const double startFrames = std::min (targetFrames + 0.5 * (double) dawBlock, (double) (kRingFrames - kReadGuard) * 0.75);
        if ((double) (w - readPos) >= startFrames && w >= (uint64_t) startFrames)
            restart (w, startFrames);
        else
        {
            st.state.store (waiting, std::memory_order_relaxed);
            silence();
            return;
        }
    }

    // reader fell more than a ring behind (engine stalled): jump back to the target
    if (w - readPos > (uint64_t) (kRingFrames - kReadGuard) || readPos > w)
    {
        st.resyncs.fetch_add (1, std::memory_order_relaxed);
        restart (w, targetFrames);
    }

    const double step = rs->nominalStep() * factor;
    const int need = rs->inputNeeded (numFrames, step);
    if ((uint64_t) need > w - readPos)
    {   // the plugin did not deliver enough audio in time: wait until the target is buffered again
        st.underruns.fetch_add (1, std::memory_order_relaxed);
        state = waiting;
        st.state.store (waiting, std::memory_order_relaxed);
        silence();
        return;
    }

    // ring -> resampler
    int left = need;
    const int scratchFrames = (int) (scratch.size() / (size_t) outCh);
    bool torn = false;
    while (left > 0)
    {
        const int n = std::min (left, scratchFrames);
        if (! readRing (s, readPos, n, scratch.data(), outCh, (int) chans)) { torn = true; break; }
        rs->push (scratch.data(), n);
        readPos += (uint64_t) n;
        left -= n;
    }
    if (torn)
    {
        st.resyncs.fetch_add (1, std::memory_order_relaxed);
        state = waiting;
        silence();
        return;
    }
    s.readPos.store (readPos, std::memory_order_release);
    s.readerHeartbeatNs.store (now, std::memory_order_release);

    // resampler -> device
    const int ch = std::min (numOut, outCh);
    for (int c = 0; c < ch; ++c) outPtrs[(size_t) c] = out[c];
    rs->process (outPtrs.data(), numFrames, step);
    for (int c = ch; c < numOut; ++c) std::fill (out[c], out[c] + numFrames, 0.0f);

    if (fadeInLeft > 0)
    {
        for (int i = 0; i < numFrames && fadeInLeft > 0; ++i, --fadeInLeft)
        {
            const float g = 1.0f - (float) fadeInLeft / (float) fadeLen;
            for (int c = 0; c < ch; ++c) out[c][i] *= g;
        }
    }

    // clock drift: keep the buffered amount at the target
    const double fill = (double) (w - readPos) + rs->pendingInput();
    const double dt = (double) numFrames / deviceRate;
    if (! emaInit) { emaFill = emaFill2 = fill; emaInit = true; }
    const double a = std::min (1.0, dt / kEmaSeconds);
    emaFill += a * (fill - emaFill);
    emaFill2 += a * (emaFill - emaFill2);
    // The first 1.5 s only measure: where the fill naturally settles depends on where in the DAW block cycle
    // the stream started. Locking the target there (within the safe range) means the correction only follows
    // the real clock drift, without an audible pitch transient at start.
    playSeconds += dt;
    if (playSeconds < 3.0)
    {
        factor = 1.0;
        if (playSeconds >= 0.5) { fillSum += fill * dt; fillTime += dt; }
    }
    else
    {
        if (lockedTarget < 0.0)
        {
            const double mean = fillTime > 0.0 ? fillSum / fillTime : emaFill2;
            // safety floor for the MEAN fill: half a DAW block + a device block + 3 ms
            const double floorFrames = 0.5 * (double) dawBlock + (double) numFrames * rs->nominalStep() + 0.003 * srcRate;
            lockedTarget = std::max (floorFrames, std::min (mean, targetFrames + 0.5 * (double) dawBlock + 0.005 * srcRate));
            lastTargetFrames = targetFrames;
            emaFill = emaFill2 = mean;
        }
        else if (std::abs (targetFrames - lastTargetFrames) > 0.001 * srcRate)
        {   // the user changed the buffer: move there slowly
            lockedTarget = targetFrames;
            lastTargetFrames = targetFrames;
        }
        const double errSeconds = (emaFill2 - lockedTarget) / srcRate;
        integral = std::max (-kMaxCorrection / kKi, std::min (kMaxCorrection / kKi, integral + errSeconds * dt));
        factor = 1.0 + std::max (-kMaxCorrection, std::min (kMaxCorrection, kKp * errSeconds + kKi * integral));
    }

    float pk0 = 0.0f, pk1 = 0.0f;
    for (int i = 0; i < numFrames; ++i)
    {
        pk0 = std::max (pk0, std::abs (out[0][i]));
        if (numOut > 1) pk1 = std::max (pk1, std::abs (out[1][i]));
    }
    if (pk0 > st.peak[0].load (std::memory_order_relaxed)) st.peak[0].store (pk0, std::memory_order_relaxed);
    if (pk1 > st.peak[1].load (std::memory_order_relaxed)) st.peak[1].store (pk1, std::memory_order_relaxed);

    st.state.store (playing, std::memory_order_relaxed);
    st.playingSlot.store (slotIndex, std::memory_order_relaxed);
    st.latencyMs.store ((fill + (double) rs->kernelHalfLength()) * 1000.0 / srcRate, std::memory_order_relaxed);
    st.driftPpm.store ((factor - 1.0) * 1.0e6, std::memory_order_relaxed);
    st.framesOut.fetch_add ((uint64_t) numFrames, std::memory_order_relaxed);
}
} // namespace streamm
