#pragma once

#include <cstdint>
#include <vector>

namespace streamm
{
/** Band-limited variable-ratio resampler (Kaiser-windowed sinc, polyphase table with linear interpolation
    between phases). Used by the engine to convert the session rate to the device rate and to absorb the drift
    between the two independent clocks. Quality: about -100 dB aliasing / imaging, flat passband to 0.91 x Nyquist
    of the lower rate.

    Input is pushed into an internal FIFO; output is pulled. prepare() allocates; push / process / reset do not. */
class Resampler
{
public:
    /** srcRate / dstRate fix the anti-aliasing cutoff and the kernel length.
        maxInputPerBlock / maxOutputPerBlock: largest push and pull sizes. */
    void prepare (double srcRate, double dstRate, int numChannels, int maxOutputPerBlock);
    void reset() noexcept;

    int getNumChannels() const noexcept { return channels; }
    double nominalStep() const noexcept { return baseStep; }     // input frames per output frame
    int kernelHalfLength() const noexcept { return half; }

    /** Number of input frames that must be available (pushed) to produce numOut frames at this step. */
    int inputNeeded (int numOut, double step) const noexcept;
    /** Free space in the FIFO, in frames. */
    int freeSpace() const noexcept { return capacity - filled; }
    int buffered() const noexcept { return filled; }
    /** Input frames buffered but not yet consumed, counted from the current read position (for latency). */
    double pendingInput() const noexcept { return (double) filled - position; }

    /** Interleaved input, stride = numChannels. */
    void push (const float* interleaved, int numFrames) noexcept;
    /** Pushes frames from a strided source (stride >= numChannels). */
    void pushStrided (const float* frames, int stride, int numFrames) noexcept;
    /** Writes numOut frames (non-interleaved outputs). step = input frames per output frame (nominal x drift).
        Requires inputNeeded (numOut, step) <= buffered(). */
    void process (float* const* out, int numOut, double step) noexcept;

private:
    int channels = 2, half = 32, phases = 512, capacity = 0, filled = 0;
    double baseStep = 1.0, position = 0.0;   // position = index (in fifo) of the next output's centre
    std::vector<float> table;                // (phases + 1) rows x (2 * half) taps
    std::vector<float> fifo;                 // planar: channels x capacity
};
} // namespace streamm
