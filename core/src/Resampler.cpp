#include "streamm/Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace streamm
{
namespace
{
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kBeta = 9.0;           // Kaiser window: ~90 dB stopband
    constexpr int kBaseHalf = 48;           // 96 taps at 1:1 / upsampling
    constexpr int kMaxHalf = 192;
    constexpr double kCutoff = 0.94;        // fraction of the lower Nyquist
    constexpr double kMaxStepFactor = 1.02; // drift correction never exceeds 2 %

    double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        const double q = x * x / 4.0;
        for (int k = 1; k < 64; ++k)
        {
            term *= q / ((double) k * (double) k);
            sum += term;
            if (term < sum * 1e-17) break;
        }
        return sum;
    }
}

void Resampler::prepare (double srcRate, double dstRate, int numChannels, int maxOutputPerBlock)
{
    channels = std::max (1, numChannels);
    baseStep = srcRate / dstRate;
    const double scale = std::min (1.0, dstRate / srcRate);       // < 1 when downsampling
    const double fc = kCutoff * scale;
    half = std::min (kMaxHalf, (int) std::ceil ((double) kBaseHalf / scale));
    const int taps = 2 * half;

    table.assign ((size_t) (phases + 1) * (size_t) taps, 0.0f);
    const double i0b = besselI0 (kBeta);
    for (int p = 0; p <= phases; ++p)
    {
        const double frac = (double) p / (double) phases;
        double sum = 0.0;
        std::vector<double> row ((size_t) taps);
        for (int k = 0; k < taps; ++k)
        {
            const double t = (double) (k - half + 1) - frac;          // distance to the output instant, in input samples
            const double u = t / (double) half;
            double w = 0.0;
            if (std::abs (u) < 1.0) w = besselI0 (kBeta * std::sqrt (1.0 - u * u)) / i0b;
            const double x = kPi * fc * t;
            const double s = std::abs (x) < 1e-12 ? 1.0 : std::sin (x) / x;
            row[(size_t) k] = fc * s * w;
            sum += row[(size_t) k];
        }
        for (int k = 0; k < taps; ++k)   // exact unity gain at DC for every phase: no level change
            table[(size_t) p * (size_t) taps + (size_t) k] = (float) (row[(size_t) k] / sum);
    }

    const int maxIn = (int) std::ceil ((double) maxOutputPerBlock * baseStep * kMaxStepFactor) + 2;
    capacity = maxIn + 4 * half + 64;
    fifo.assign ((size_t) channels * (size_t) capacity, 0.0f);
    reset();
}

void Resampler::reset() noexcept
{
    std::fill (fifo.begin(), fifo.end(), 0.0f);
    filled = half;                 // zeros before the first real sample
    position = (double) half;      // first output is centred on the first real sample
}

int Resampler::inputNeeded (int numOut, double step) const noexcept
{
    if (numOut <= 0) return 0;
    const double last = position + (double) (numOut - 1) * step;
    const int needed = (int) std::floor (last) + half + 1;
    return std::max (0, needed - filled);
}

void Resampler::push (const float* interleaved, int numFrames) noexcept
{
    pushStrided (interleaved, channels, numFrames);
}

void Resampler::pushStrided (const float* frames, int stride, int numFrames) noexcept
{
    numFrames = std::min (numFrames, capacity - filled);
    for (int c = 0; c < channels; ++c)
    {
        float* dst = fifo.data() + (size_t) c * (size_t) capacity + (size_t) filled;
        const float* src = frames + c;
        for (int i = 0; i < numFrames; ++i)
            dst[i] = src[(size_t) i * (size_t) stride];
    }
    filled += numFrames;
}

void Resampler::process (float* const* out, int numOut, double step) noexcept
{
    const int taps = 2 * half;
    double pos = position;
    for (int n = 0; n < numOut; ++n)
    {
        const double fl = std::floor (pos);
        const int i = (int) fl;
        const double phase = (pos - fl) * (double) phases;
        int pi = (int) phase;
        if (pi >= phases) pi = phases - 1;
        const float pf = (float) (phase - (double) pi);
        const float* r0 = table.data() + (size_t) pi * (size_t) taps;
        const float* r1 = r0 + taps;
        const int first = i - half + 1;

        if (first < 0 || first + taps > filled)
        {   // not enough input (caller bug): emit silence rather than read outside the fifo
            for (int c = 0; c < channels; ++c) out[c][n] = 0.0f;
            pos += step;
            continue;
        }
        for (int c = 0; c < channels; ++c)
        {
            const float* x = fifo.data() + (size_t) c * (size_t) capacity + (size_t) first;
            float acc0 = 0.0f, acc1 = 0.0f;
            for (int k = 0; k < taps; ++k)
            {
                acc0 += r0[k] * x[k];
                acc1 += r1[k] * x[k];
            }
            out[c][n] = acc0 + pf * (acc1 - acc0);
        }
        pos += step;
    }

    // drop the input that no future output can need
    int drop = (int) std::floor (pos) - half + 1;
    drop = std::max (0, std::min (drop, filled));
    if (drop > 0)
    {
        const int keep = filled - drop;
        for (int c = 0; c < channels; ++c)
        {
            float* base = fifo.data() + (size_t) c * (size_t) capacity;
            std::memmove (base, base + drop, (size_t) keep * sizeof (float));
        }
        filled = keep;
        pos -= (double) drop;
    }
    position = pos;
}
} // namespace streamm
