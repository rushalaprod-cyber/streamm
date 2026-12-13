// streamm : tests of the transport, resampler and engine pipeline (no DAW, no audio device needed).
// Every check prints "ok" or "ECHEC"; exit code 1 if any check fails.

#include "streamm/Protocol.h"
#include "streamm/SharedMemory.h"
#include "streamm/StreamWriter.h"
#include "streamm/StreamPipeline.h"
#include "streamm/Resampler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------- allocation counter
static std::atomic<long long> gAllocs { 0 };
static std::atomic<bool> gCountAllocs { false };
void* operator new (std::size_t n)
{
    if (gCountAllocs.load (std::memory_order_relaxed)) gAllocs.fetch_add (1);
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

using namespace streamm;

static int gPass = 0, gFail = 0;
static void check (bool ok, const std::string& what)
{
    std::printf ("%s  %s\n", ok ? "ok   " : "ECHEC", what.c_str());
    std::fflush (stdout);
    (ok ? gPass : gFail)++;
}
static std::string fmt (const char* f, double a, double b = 0, double c = 0, double d = 0)
{
    char buf[512];
    std::snprintf (buf, sizeof (buf), f, a, b, c, d);
    return buf;
}

static const char* testShmName()
{
#if defined (_WIN32)
    return "Local\\streamm.test";
#else
    return "/streamm.test";
#endif
}

// deterministic, bit-reproducible test signal: frame index -> sample value (includes values > 1.0)
static float sig (uint64_t frame, int ch) { return (float) ((int64_t) ((frame * 7919u + (uint64_t) ch * 104729u) % 65521u) - 32760) / 8192.0f; }

static constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- helpers
struct Writer
{
    StreamWriter w;
    bool ok = false;
    explicit Writer (const char* name, uint32_t rate, uint32_t ch, uint32_t block)
    {
        std::string err;
        ok = w.connect (err, testShmName()) && w.claimSlot (name);
        if (ok) { w.setFormat (rate, ch, block); w.setStreaming (true); }
    }
};

/** sine fit on a window: SNR in dB of y against the best sine at angular frequency w (rad/sample).
    sin / cos by rotation (fast, accurate enough for windows of a few thousand samples). */
static double sineSnr (const float* y, int n, double w)
{
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0;
    double s = 0, c = 1;
    const double cw = std::cos (w), sw = std::sin (w);
    for (int i = 0; i < n; ++i)
    {
        ss += s * s; cc += c * c; sc += s * c; ys += y[i] * s; yc += y[i] * c;
        const double ns = s * cw + c * sw, nc = c * cw - s * sw; s = ns; c = nc;
    }
    const double det = ss * cc - sc * sc;
    const double a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    double sigE = 0, resE = 0;
    s = 0; c = 1;
    for (int i = 0; i < n; ++i)
    {
        const double fit = a * s + b * c;
        sigE += fit * fit;
        resE += (y[i] - fit) * (y[i] - fit);
        const double ns = s * cw + c * sw, nc = c * cw - s * sw; s = ns; c = nc;
    }
    return 10.0 * std::log10 (sigE / std::max (resE, 1e-30));
}

/** best SNR over frequencies within +-0.2 % of the guess (clock correction changes the pitch by a few ppm) */
static double bestSnr (const float* y, int n, double wGuess)
{
    double lo = wGuess * 0.998, hi = wGuess * 1.002, best = -1e9;
    // coarse grid then ternary refinement around the best cell
    const int grid = 41;
    int bi = 0;
    for (int k = 0; k < grid; ++k)
    {
        const double v = sineSnr (y, n, lo + (hi - lo) * k / (grid - 1));
        if (v > best) { best = v; bi = k; }
    }
    double a = lo + (hi - lo) * std::max (0, bi - 1) / (grid - 1), b = lo + (hi - lo) * std::min (grid - 1, bi + 1) / (grid - 1);
    for (int it = 0; it < 40; ++it)
    {
        const double m1 = a + (b - a) / 3, m2 = b - (b - a) / 3;
        if (sineSnr (y, n, m1) < sineSnr (y, n, m2)) a = m1; else b = m2;
    }
    return std::max (best, sineSnr (y, n, 0.5 * (a + b)));
}

/** largest |second difference| relative to the largest a clean sine of amplitude amp can have (amp x w^2).
    > 1 means a discontinuity (click / dropout / crackle) somewhere in the block. */
static double clickRatio (const float* y, int n, double amp, double w)
{
    double worst = 0;
    for (int i = 1; i + 1 < n; ++i)
        worst = std::max (worst, std::abs ((double) y[i + 1] - 2.0 * y[i] + (double) y[i - 1]));
    return worst / (amp * w * w);
}

// ---------------------------------------------------------------- tests
static void testSharedText()
{
    SharedMemory m; std::string err;
    const bool opened = m.open (testShmName(), kSharedBytes, err);
    check (opened, "memoire partagee ouverte (" + std::to_string (kSharedBytes / 1024) + " Kio)" + (opened ? "" : " : " + err));
    if (! opened) return;
    const char* msg = nullptr;
    Header* h = attachHeader (m.data(), m.size(), &msg);
    check (h != nullptr, "en-tete initialise et compatible");
    if (h == nullptr) return;
    h->engineMessage.set ("Périphérique « streamm Audio » ouvert");
    char out[128];
    check (h->engineMessage.get (out, sizeof (out)) && std::string (out) == "Périphérique « streamm Audio » ouvert", "texte partage (UTF-8) relu a l'identique");
}

static void testBitExact (uint32_t channels, double seconds)
{
    Writer wr ("exact", 48000, channels, 4096);
    check (wr.ok, fmt ("ecrivain connecte, %g canaux", channels));
    if (! wr.ok) return;
    Slot* s = wr.w.getSlot();
    std::mt19937 rng (1234 + channels);
    const uint64_t total = (uint64_t) (seconds * 48000);
    std::vector<std::vector<float>> in (channels, std::vector<float> (4096));
    std::vector<const float*> ptr (channels);
    std::vector<float> rd (4096 * channels);
    uint64_t written = 0, readP = s->writePos.load(), base = s->writePos.load();
    uint64_t errors = 0, torn = 0;
    float maxAbs = 0;
    while (written < total)
    {
        const int n = (int) std::min<uint64_t> (1 + rng() % 4096, total - written);
        for (uint32_t c = 0; c < channels; ++c)
        {
            for (int i = 0; i < n; ++i) in[c][(size_t) i] = sig (written + (uint64_t) i, (int) c);
            ptr[c] = in[c].data();
        }
        wr.w.write (ptr.data(), (int) channels, n);
        written += (uint64_t) n;
        // reader keeps up with random chunk sizes
        while (s->writePos.load() - readP > 0)
        {
            const int m = (int) std::min<uint64_t> (1 + rng() % 4096, s->writePos.load() - readP);
            if (! readRing (*s, readP, m, rd.data(), (int) channels, (int) channels)) { ++torn; break; }
            for (int f = 0; f < m; ++f)
                for (uint32_t c = 0; c < channels; ++c)
                {
                    const float v = rd[(size_t) f * channels + c];
                    maxAbs = std::max (maxAbs, std::abs (v));
                    if (v != sig (readP - base + (uint64_t) f, (int) c)) ++errors;
                }
            readP += (uint64_t) m;
        }
    }
    check (readP - base == total && errors == 0 && torn == 0,
           fmt ("transport bit-exact %g canaux, %g s, blocs aleatoires : %g echantillons faux, 0 perte", channels, seconds, (double) errors));
    check (maxAbs > 3.9f, fmt ("aucun ecretage : crete transmise %.3f (> 1.0 conservee)", maxAbs));
}

static void testMultiInstances()
{
    std::vector<std::unique_ptr<StreamWriter>> ws;
    std::string err;
    int claimed = 0;
    for (int i = 0; i < kMaxSlots; ++i)
    {
        auto w = std::make_unique<StreamWriter>();
        if (w->connect (err, testShmName()) && w->claimSlot (("inst " + std::to_string (i)).c_str())) ++claimed;
        ws.push_back (std::move (w));
    }
    // the instances of the previous tests were released by their destructors
    check (claimed == kMaxSlots, fmt ("%g instances simultanees obtiennent chacune un flux", claimed));
    std::vector<int> idx;
    for (auto& w : ws) idx.push_back (w->slotIndex());
    std::sort (idx.begin(), idx.end());
    check (std::unique (idx.begin(), idx.end()) == idx.end(), "flux distincts pour chaque instance");

    StreamWriter extra;
    check (extra.connect (err, testShmName()) && ! extra.claimSlot ("en trop"), "instance de trop refusee proprement (pas de plantage)");

    // each instance writes its own constant; no cross-talk
    for (size_t i = 0; i < ws.size(); ++i)
    {
        ws[i]->setFormat (48000, 2, 256);
        ws[i]->setStreaming (true);
        std::vector<float> a (256, (float) i), b (256, -(float) i);
        const float* p[2] = { a.data(), b.data() };
        ws[i]->write (p, 2, 256);
    }
    bool clean = true;
    std::vector<float> rd (256 * 2);
    for (size_t i = 0; i < ws.size(); ++i)
    {
        Slot* s = ws[i]->getSlot();
        readRing (*s, s->writePos.load() - 256, 256, rd.data(), 2, 2);
        for (int f = 0; f < 256; ++f) clean &= rd[(size_t) f * 2] == (float) i && rd[(size_t) f * 2 + 1] == -(float) i;
    }
    check (clean, "aucun melange entre les flux des instances");

    // slot left by a crashed process is reclaimed
    Header* h = ws[0]->getHeader();
    const int crashed = ws[3]->slotIndex();
    h->slots[crashed].ownerPid.store (0x7ffffff0ull);   // a pid that does not exist
    StreamWriter after;
    after.connect (err, testShmName());
    check (after.claimSlot ("apres plantage") && after.slotIndex() == crashed, "flux d'une instance plantee recupere");

    ws.clear();
    int free = 0;
    for (int i = 0; i < kMaxSlots; ++i) free += h == nullptr ? 0 : 0;
    StreamWriter probe; probe.connect (err, testShmName());
    for (int i = 0; i < kMaxSlots; ++i) free += probe.getHeader()->slots[i].state.load() == slotFree ? 1 : 0;
    check (free == kMaxSlots - 1, fmt ("flux liberes a la fermeture des instances (%g libres sur %g)", free, kMaxSlots - 1));
}

static void testWriterNeverBlocks()
{
    Writer wr ("sans moteur", 48000, 2, 512);
    std::vector<float> a (512, 0.25f), b (512, -0.25f);
    const float* p[2] = { a.data(), b.data() };
    double worstUs = 0, totalUs = 0;
    const int blocks = 60 * 48000 / 512;   // one minute of audio without any reader
    gAllocs = 0; gCountAllocs = true;
    for (int i = 0; i < blocks; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        wr.w.write (p, 2, 512);
        const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
        worstUs = std::max (worstUs, us); totalUs += us;
    }
    gCountAllocs = false;
    check (gAllocs.load() == 0, "0 allocation memoire dans write() (thread audio)");
    const double cpu = totalUs / (60.0 * 1e6) * 100.0;
    check (cpu < 1.0, fmt ("cout de l'emetteur sans moteur : %.4f %% d'un coeur, pire bloc %.1f us (blocs de 512)", cpu, worstUs));
    check (worstUs < 2000.0, fmt ("aucun blocage : pire bloc %.1f us < 2 ms", worstUs));
}

static void testTornDetection()
{
    Writer wr ("lent", 48000, 2, 512);
    Slot* s = wr.w.getSlot();
    const uint64_t start = s->writePos.load();
    std::vector<float> a (512, 1.0f);
    const float* p[2] = { a.data(), a.data() };
    for (int i = 0; i < (int) (kRingFrames / 512) + 4; ++i) wr.w.write (p, 2, 512);
    std::vector<float> rd (64 * 2);
    check (! readRing (*s, start, 64, rd.data(), 2, 2), "lecteur depasse par l'ecrivain : detecte (resynchronisation, pas de son corrompu)");
    check (readRing (*s, s->writePos.load() - 1024, 64, rd.data(), 2, 2), "lecture recente valide");
}

static void testResamplerQuality()
{
    const uint32_t rates[] = { 44100, 48000, 88200, 96000, 176400, 192000 };
    for (double dst : { 48000.0, 44100.0 })
        for (uint32_t src : rates)
        {
            Resampler r;
            r.prepare (src, dst, 2, 1024);
            const double f = 997.0;    // not a sub-multiple of any rate
            const int outN = (int) dst * 2;
            std::vector<float> o0 (outN), o1 (outN);
            uint64_t inPos = 0;
            int done = 0;
            std::vector<float> in;
            while (done < outN)
            {
                const int n = std::min (480, outN - done);
                const int need = r.inputNeeded (n, r.nominalStep());
                in.resize ((size_t) need * 2);
                for (int i = 0; i < need; ++i)
                {
                    const float v = (float) (0.5 * std::sin (2 * kPi * f * (double) (inPos + i) / src));
                    in[(size_t) i * 2] = v; in[(size_t) i * 2 + 1] = -v;
                }
                inPos += (uint64_t) need;
                r.push (in.data(), need);
                float* o[2] = { o0.data() + done, o1.data() + done };
                r.process (o, n, r.nominalStep());
                done += n;
            }
            const int skip = (int) dst / 2;   // after the kernel latency
            const double snr = sineSnr (o0.data() + skip, outN - skip, 2 * kPi * f / dst);
            double pk = 0;
            for (int i = skip; i < outN; ++i) pk = std::max (pk, (double) std::abs (o0[(size_t) i]));
            const double gainDb = 20 * std::log10 (pk / 0.5);
            check (snr > 90.0 && std::abs (gainDb) < 0.01,
                   fmt ("conversion %g -> %g Hz : sinus 997 Hz, SNR %.1f dB, gain %+.4f dB", src, dst, snr, gainDb));
        }

    // anti-aliasing: 30 kHz at 192 kHz must vanish at 48 kHz
    {
        Resampler r; r.prepare (192000, 48000, 1, 1024);
        std::vector<float> o (48000);
        int done = 0; uint64_t inPos = 0; std::vector<float> in;
        while (done < 48000)
        {
            const int n = std::min (512, 48000 - done);
            const int need = r.inputNeeded (n, r.nominalStep());
            in.resize ((size_t) need);
            for (int i = 0; i < need; ++i) in[(size_t) i] = (float) (0.5 * std::sin (2 * kPi * 30000.0 * (double) (inPos + i) / 192000.0));
            inPos += (uint64_t) need;
            r.push (in.data(), need);
            float* op[1] = { o.data() + done };
            r.process (op, n, r.nominalStep());
            done += n;
        }
        double pk = 0;
        for (int i = 4800; i < 48000; ++i) pk = std::max (pk, (double) std::abs (o[(size_t) i]));
        const double db = 20 * std::log10 (std::max (pk, 1e-12) / 0.5);
        check (db < -80.0, fmt ("anti-repliement 192 -> 48 kHz : 30 kHz attenue de %.1f dB", -db));
    }
    // passband flatness at 48 -> 48 (drift correction only)
    for (double f : { 20.0, 1000.0, 10000.0, 18000.0, 20000.0 })
    {
        Resampler r; r.prepare (48000, 48000, 1, 1024);
        std::vector<float> o (48000); int done = 0; uint64_t inPos = 0; std::vector<float> in;
        while (done < 48000)
        {
            const int n = std::min (512, 48000 - done);
            const double step = 1.0002;   // 200 ppm correction
            const int need = r.inputNeeded (n, step);
            in.resize ((size_t) need);
            for (int i = 0; i < need; ++i) in[(size_t) i] = (float) (0.5 * std::sin (2 * kPi * f * (double) (inPos + i) / 48000.0));
            inPos += (uint64_t) need;
            r.push (in.data(), need);
            float* op[1] = { o.data() + done };
            r.process (op, n, step);
            done += n;
        }
        double sum = 0; int cnt = 0;
        for (int i = 9600; i < 48000; ++i) { sum += (double) o[(size_t) i] * o[(size_t) i]; ++cnt; }
        const double db = 10 * std::log10 (sum / cnt / 0.125);
        check (std::abs (db) < 0.05, fmt ("reponse 48 -> 48 kHz avec correction d'horloge, %g Hz : %+.3f dB", f, db));
    }
}

struct SimResult { uint64_t underruns = 0, resyncs = 0; double maxClick = 0, minSnr = 1e9, latMin = 1e9, latMax = 0, target = 0, drift = 0, cpuPct = 0; long long allocs = 0; };

/** Simulated DAW clock (srcRate x (1 + ppm)) feeding the pipeline at device rate, with a sine. */
static SimResult simulate (double srcRate, double ppm, double devRate, int dawBlock, int devBlock, double seconds,
                           bool variableDawBlocks, double targetMs = 30.0, double toneHz = 1000.0, int analyseEvery = 1)
{
    SimResult res;
    Writer wr ("sim", (uint32_t) srcRate, 2, (uint32_t) dawBlock);
    if (! wr.ok) { res.underruns = 999; return res; }
    StreamPipeline pipe;
    pipe.prepare (wr.w.getHeader(), devRate, devBlock, 2);
    pipe.setTargetLatencyMs (targetMs);
    pipe.setSlot (wr.w.slotIndex());

    const double srcActual = srcRate * (1.0 + ppm * 1e-6);
    std::mt19937 rng (42);
    std::vector<float> a (8192), b (8192);
    const float* p[2] = { a.data(), b.data() };
    std::vector<float> o0 (devBlock), o1 (devBlock);
    float* o[2] = { o0.data(), o1.data() };

    const int window = (int) devRate / 50;          // 20 ms analysis windows
    int windowIndex = 0;
    std::vector<float> prev;
    std::vector<float> win; win.reserve ((size_t) window);
    uint64_t srcFrames = 0;
    double devTime = 0, srcTime = 0;
    const double settle = 3.0;
    double procUs = 0;
    const double wOut = 2 * kPi * toneHz / devRate;   // nominal; refined by bestSnr
    bool counting = false;

    // prefill the DAW side a little so both clocks start together
    while (devTime < seconds)
    {
        // DAW produces blocks while its clock is ahead
        while (srcTime <= devTime + 0.001)
        {
            int n = dawBlock;
            if (variableDawBlocks) n = 1 + (int) (rng() % (unsigned) dawBlock);
            for (int i = 0; i < n; ++i)
            {
                const float v = (float) (0.5 * std::sin (2 * kPi * toneHz * (double) (srcFrames + (uint64_t) i) / srcRate));
                a[(size_t) i] = v; b[(size_t) i] = -v;
            }
            wr.w.write (p, 2, n);
            srcFrames += (uint64_t) n;
            srcTime += (double) n / srcActual;
        }
        if (! counting && devTime >= settle)
        {
            counting = true;
            res.underruns = pipe.stats().underruns.load();
            res.resyncs = pipe.stats().resyncs.load();
            gAllocs = 0; gCountAllocs = true;
        }
        const auto t0 = std::chrono::steady_clock::now();
        pipe.process (o, 2, devBlock);
        procUs += std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
        devTime += (double) devBlock / devRate;
        if (counting)
        {
            gCountAllocs = false;
            const double lat = pipe.stats().latencyMs.load();
            res.latMin = std::min (res.latMin, lat); res.latMax = std::max (res.latMax, lat);
            for (int i = 0; i < devBlock; ++i)
            {
                win.push_back (o0[(size_t) i]);
                if ((int) win.size() == window)
                {
                    // clicks: every sample is checked (window joined to the previous one)
                    std::vector<float> joined (prev); if (prev.empty()) joined.clear(); joined.insert (joined.end(), win.begin(), win.end());
                    res.maxClick = std::max (res.maxClick, clickRatio (joined.data(), (int) joined.size(), 0.5, wOut * 1.002));
                    prev.assign (win.end() - 2, win.end());
                    if (windowIndex++ % analyseEvery == 0)
                        res.minSnr = std::min (res.minSnr, bestSnr (win.data(), window, wOut));
                    win.clear();
                }
            }
            gCountAllocs = true;
        }
    }
    gCountAllocs = false;
    res.allocs = gAllocs.load();
    res.underruns = pipe.stats().underruns.load() - res.underruns;
    res.resyncs = pipe.stats().resyncs.load() - res.resyncs;
    res.target = pipe.stats().targetMs.load();
    res.drift = pipe.stats().driftPpm.load();
    res.cpuPct = procUs / (seconds * 1e6) * 100.0;
    return res;
}

static void testPipeline()
{
    struct Case { double src, ppm, dev; int daw, devB; bool var; double secs; };
    const Case cases[] = {
        { 48000, 0, 48000, 512, 480, false, 20 },
        { 48000, 150, 48000, 1024, 480, false, 30 },
        { 48000, -150, 48000, 256, 512, false, 30 },
        { 44100, 80, 48000, 512, 480, false, 20 },
        { 88200, -60, 48000, 1024, 480, false, 15 },
        { 96000, 100, 48000, 2048, 480, false, 15 },
        { 176400, 40, 48000, 1024, 480, false, 10 },
        { 192000, -40, 48000, 4096, 1024, false, 10 },
        { 48000, 120, 44100, 128, 441, false, 20 },
        { 96000, 0, 96000, 512, 512, false, 15 },
        { 48000, 300, 48000, 1024, 480, true, 30 },   // FL Studio style variable block sizes
    };
    for (const auto& c : cases)
    {
        const auto r = simulate (c.src, c.ppm, c.dev, c.daw, c.devB, c.secs, c.var);
        char buf[512];
        std::snprintf (buf, sizeof (buf),
                       "flux %g Hz (horloge %+g ppm) -> peripherique %g Hz, blocs %d%s/%d, %g s : %llu coupure, %llu resync, "
                       "clic max %.3f, SNR min %.1f dB, latence %.1f-%.1f ms (cible %.1f), correction %+.0f ppm, CPU %.3f %%",
                       c.src, c.ppm, c.dev, c.daw, c.var ? " variables" : "", c.devB, c.secs,
                       (unsigned long long) r.underruns, (unsigned long long) r.resyncs, r.maxClick, r.minSnr, r.latMin, r.latMax, r.target, r.drift, r.cpuPct);
        check (r.underruns == 0 && r.resyncs == 0 && r.maxClick < 1.0 && r.minSnr > 90.0 && r.allocs == 0 && r.latMax < r.target * 1.6 + 5, buf);
    }
}

static void testLongSession()
{
    const auto r = simulate (48000, 95, 48000, 512, 480, 3600.0, false, 30.0, 440.0, 50);
    check (r.underruns == 0 && r.resyncs == 0 && r.maxClick < 1.0 && r.minSnr > 90.0 && r.allocs == 0,
           fmt ("session longue 1 h (simulee, 95 ppm d'ecart d'horloge) : 0 coupure, clic max %.3f, SNR min %.1f dB, CPU %.3f %%",
                r.maxClick, r.minSnr, r.cpuPct));
    check (std::abs (r.drift - 95.0) < 20.0, fmt ("correction d'horloge convergee : %+.1f ppm appliques pour +95 ppm reels", r.drift));
    check (r.latMax < r.target + 15.0, fmt ("latence stable sur 1 h : max %.1f ms pour une cible de %.1f ms", r.latMax, r.target));
}

static void testDisconnectReconnect()
{
    Writer wr ("reco", 48000, 2, 512);
    std::vector<float> a (512, 0.5f);
    const float* p[2] = { a.data(), a.data() };
    std::vector<float> o0 (480), o1 (480);
    float* o[2] = { o0.data(), o1.data() };

    auto run = [&] (StreamPipeline& pipe, int blocks)
    {
        double t = 0, src = 0;
        for (int i = 0; i < blocks; ++i)
        {
            while (src <= t + 0.001) { wr.w.write (p, 2, 512); src += 512.0 / 48000.0; }
            pipe.process (o, 2, 480);
            t += 480.0 / 48000.0;
        }
    };
    {
        StreamPipeline pipe; pipe.prepare (wr.w.getHeader(), 48000, 480, 2);
        pipe.setSlot (wr.w.slotIndex());
        run (pipe, 300);
        check (pipe.stats().state.load() == StreamPipeline::playing && std::abs (o0[100] - 0.5f) < 1e-3, "moteur lit le flux");
    }   // engine "quits"
    std::this_thread::sleep_for (std::chrono::milliseconds (20));
    {   // engine restarts while the plugin kept writing
        StreamPipeline pipe; pipe.prepare (wr.w.getHeader(), 48000, 480, 2);
        pipe.setSlot (wr.w.slotIndex());
        run (pipe, 300);
        check (pipe.stats().state.load() == StreamPipeline::playing && pipe.stats().underruns.load() == 0,
               "moteur relance : reprise automatique du flux sans action dans le DAW");

        // streaming switched off in the plugin -> silence, then on again -> playing
        wr.w.setStreaming (false);
        for (int i = 0; i < 10; ++i) pipe.process (o, 2, 480);
        const bool silent = pipe.stats().state.load() == StreamPipeline::waiting && o0[0] == 0.0f && o0[479] == 0.0f;
        wr.w.setStreaming (true);
        run (pipe, 100);
        check (silent && pipe.stats().state.load() == StreamPipeline::playing, "streaming coupe puis relance depuis le plugin : silence puis reprise");

        // DAW stops calling the plugin (stale) -> waiting, then resumes
        std::this_thread::sleep_for (std::chrono::milliseconds (300));
        pipe.process (o, 2, 480);
        const bool waited = pipe.stats().state.load() == StreamPipeline::waiting;
        run (pipe, 100);
        check (waited && pipe.stats().state.load() == StreamPipeline::playing, "DAW en pause (plus d'audio) puis reprise : detecte et repris");

        // plugin removed and re-inserted (new slot generation, other sample rate)
        const int idx = wr.w.slotIndex();
        wr.w.releaseSlot();
        pipe.process (o, 2, 480);
        check (pipe.stats().state.load() != StreamPipeline::playing, "plugin retire : le moteur arrete ce flux");
        wr.w.claimSlot ("reinsere");
        wr.w.setFormat (96000, 2, 512);
        wr.w.setStreaming (true);
        pipe.setSlot (wr.w.slotIndex());
        double t = 0, src = 0;
        for (int i = 0; i < 200; ++i)
        {
            while (src <= t + 0.001) { wr.w.write (p, 2, 512); src += 512.0 / 96000.0; }
            pipe.process (o, 2, 480);
            t += 480.0 / 48000.0;
        }
        check (pipe.stats().state.load() == StreamPipeline::playing && pipe.stats().sourceRate.load() == 96000 && idx >= 0,
               "plugin reinsere a 96 kHz : flux repris et converti");
    }
}

static void testUnsupportedRate()
{
    Writer wr ("rate", 22050, 2, 512);
    StreamPipeline pipe; pipe.prepare (wr.w.getHeader(), 48000, 480, 2);
    pipe.setSlot (wr.w.slotIndex());
    std::vector<float> a (512, 0.5f); const float* p[2] = { a.data(), a.data() };
    std::vector<float> o0 (480, 1.f), o1 (480, 1.f); float* o[2] = { o0.data(), o1.data() };
    wr.w.write (p, 2, 512);
    pipe.process (o, 2, 480);
    check (pipe.stats().state.load() == StreamPipeline::unsupportedRate && o0[0] == 0.0f, "frequence non prise en charge (22,05 kHz) : signalee, silence, pas de plantage");
}

// ---------------------------------------------------------------- cross-process
static int childWriter (double seconds)
{
    StreamWriter w; std::string err;
    if (! w.connect (err, testShmName()) || ! w.claimSlot ("processus enfant")) { std::printf ("enfant: %s\n", err.c_str()); return 2; }
    w.setFormat (48000, 2, 480);
    w.setStreaming (true);
    std::vector<float> a (480), b (480);
    const float* p[2] = { a.data(), b.data() };
    const uint64_t total = (uint64_t) (seconds * 48000);
    uint64_t done = 0;
    const auto start = std::chrono::steady_clock::now();
    while (done < total)
    {
        for (int i = 0; i < 480; ++i) { a[(size_t) i] = sig (done + (uint64_t) i, 0); b[(size_t) i] = sig (done + (uint64_t) i, 1); }
        w.write (p, 2, 480);
        done += 480;
        std::this_thread::sleep_until (start + std::chrono::microseconds ((long long) ((double) done / 48000.0 * 1e6)));
    }
    std::this_thread::sleep_for (std::chrono::milliseconds (300));
    return 0;
}

static void testCrossProcess (const char* exe)
{
    std::atomic<int> childRc { -1 };
    std::thread t ([&] {
        std::string cmd = std::string ("\"") + exe + "\" --child-writer 3";
#if defined (_WIN32)
        cmd = "\"" + cmd + "\"";
#endif
        childRc = std::system (cmd.c_str());
    });
    StreamWriter probe; std::string err;
    probe.connect (err, testShmName());
    Header* h = probe.getHeader();
    // find the child's slot
    int slot = -1;
    for (int tries = 0; tries < 300 && slot < 0; ++tries)
    {
        for (int i = 0; i < kMaxSlots; ++i)
        {
            char name[128];
            if (h->slots[i].state.load() == slotActive && h->slots[i].name.get (name, sizeof (name)) && std::string (name) == "processus enfant")
                slot = i;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    uint64_t errors = 0, got = 0;
    if (slot >= 0)
    {
        Slot& s = h->slots[slot];
        uint64_t base = 0;
        // the child may have written a few blocks already; data index = position - base where base = writePos at claim
        // the child starts at frame 0 at its first write: recover base from the first frame value
        std::vector<float> rd (4096 * 2);
        uint64_t rp = 0;
        bool synced = false;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds (6);
        while (std::chrono::steady_clock::now() < until && got < 3 * 48000)
        {
            const uint64_t w = s.writePos.load();
            if (! synced)
            {
                if (w == 0) { std::this_thread::sleep_for (std::chrono::milliseconds (1)); continue; }
                // search the start: the child wrote frames [w0, w) since claim, with w0 = readPos stored at claim
                base = s.readPos.load();
                rp = base; synced = true;
            }
            if (w > rp)
            {
                const int m = (int) std::min<uint64_t> (4096, w - rp);
                if (! readRing (s, rp, m, rd.data(), 2, 2)) { errors += 1000000; break; }
                for (int f = 0; f < m; ++f)
                    for (int c = 0; c < 2; ++c)
                        if (rd[(size_t) f * 2 + (size_t) c] != sig (rp - base + (uint64_t) f, c)) ++errors;
                rp += (uint64_t) m; got += (uint64_t) m;
            }
            else std::this_thread::sleep_for (std::chrono::milliseconds (2));
        }
    }
    t.join();
    check (slot >= 0 && got == 3 * 48000 && errors == 0 && childRc == 0,
           fmt ("deux processus (plugin / moteur) : %g echantillons recus en temps reel, %g faux", (double) got, (double) errors));
}

int main (int argc, char** argv)
{
    if (argc >= 3 && std::string (argv[1]) == "--child-writer")
        return childWriter (std::atof (argv[2]));

    SharedMemory::unlinkName (testShmName());
    std::printf ("streamm : tests du transport, du convertisseur et du moteur (%zu octets de memoire partagee)\n", kSharedBytes);

    const std::string only = (argc >= 3 && std::string (argv[1]) == "--only") ? argv[2] : "";
    auto run = [&] (const char* name, auto fn) { if (only.empty() || only == name) fn(); };
    run ("texte", [] { testSharedText(); });
    run ("exact", [] { testBitExact (2, 30); testBitExact (8, 10); testBitExact (1, 5); });
    run ("instances", [] { testMultiInstances(); });
    run ("blocage", [] { testWriterNeverBlocks(); testTornDetection(); });
    run ("convertisseur", [] { testResamplerQuality(); });
    run ("moteur", [] { testPipeline(); });
    run ("reconnexion", [] { testDisconnectReconnect(); testUnsupportedRate(); });
    run ("processus", [&] { testCrossProcess (argv[0]); });
    run ("longue", [] { testLongSession(); });

    SharedMemory::unlinkName (testShmName());
    std::printf ("\n%d verifications passees, %d echecs\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
