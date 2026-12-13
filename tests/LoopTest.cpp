// streamm : real loop test on a real machine (not on CI: needs the virtual device).
// A fake DAW thread plays a sine through the installed streamm.vst3 in real time, the streamm engine (started by
// the plugin itself, like in a DAW) plays it on the virtual device, and this program records the other side of the
// virtual device ("CABLE Output" on Windows, "streamm Audio" on macOS) exactly like OBS or Discord would.
// It then checks continuity (no dropout, no click), pitch and quality over the whole recording.
//
// streammLoopTest [--seconds 60] [--plugin <path to streamm.vst3>] [--input <capture device name part>]

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <cmath>
#include <cstdio>

static int gPass = 0, gFail = 0;
static void check (bool ok, const juce::String& what)
{
    std::printf ("%s  %s\n", ok ? "ok   " : "ECHEC", what.toRawUTF8());
    std::fflush (stdout);
    (ok ? gPass : gFail)++;
}

static double sineSnr (const float* y, int n, double w)
{
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0, s = 0, c = 1;
    const double cw = std::cos (w), sw = std::sin (w);
    for (int i = 0; i < n; ++i)
    {
        ss += s * s; cc += c * c; sc += s * c; ys += y[i] * s; yc += y[i] * c;
        const double ns = s * cw + c * sw, nc = c * cw - s * sw; s = ns; c = nc;
    }
    const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    double se = 0, re = 0; s = 0; c = 1;
    for (int i = 0; i < n; ++i)
    {
        const double f = a * s + b * c;
        se += f * f; re += (y[i] - f) * (y[i] - f);
        const double ns = s * cw + c * sw, nc = c * cw - s * sw; s = ns; c = nc;
    }
    return 10 * std::log10 (se / std::max (re, 1e-30));
}

static double bestSnr (const float* y, int n, double w0, double* wOut = nullptr)
{
    double lo = w0 * 0.995, hi = w0 * 1.005, best = -1e9, bw = w0;
    for (int k = 0; k <= 200; ++k)
    {
        const double w = lo + (hi - lo) * k / 200.0, v = sineSnr (y, n, w);
        if (v > best) { best = v; bw = w; }
    }
    double a = bw - (hi - lo) / 200.0, b = bw + (hi - lo) / 200.0;
    for (int it = 0; it < 50; ++it)
    {
        const double m1 = a + (b - a) / 3, m2 = b - (b - a) / 3;
        if (sineSnr (y, n, m1) < sineSnr (y, n, m2)) a = m1; else b = m2;
    }
    if (wOut) *wOut = 0.5 * (a + b);
    return std::max (best, sineSnr (y, n, 0.5 * (a + b)));
}

class Recorder : public juce::AudioIODeviceCallback
{
public:
    juce::AudioBuffer<float> rec;
    std::atomic<int> pos { 0 };
    std::atomic<double> firstMs { 0.0 };
    double rate = 48000;
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
        const int p = pos.load();
        if (p == 0) firstMs = juce::Time::getMillisecondCounterHiRes() - 1000.0 * n / rate;
        const int m = juce::jmin (n, rec.getNumSamples() - p);
        for (int c = 0; c < juce::jmin (2, numIn); ++c)
            if (in[c] != nullptr && m > 0) rec.copyFrom (c, p, in[c], m);
        if (m > 0) pos.store (p + m);
    }
    void audioDeviceAboutToStart (juce::AudioIODevice* d) override { rate = d->getCurrentSampleRate(); }
    void audioDeviceStopped() override {}
};

class FakeDaw : public juce::Thread
{
public:
    FakeDaw (juce::AudioPluginInstance& p, double r, int b) : Thread ("fake DAW"), plugin (p), rate (r), block (b) {}
    void run() override
    {
        juce::AudioBuffer<float> buf (2, block);
        juce::MidiBuffer midi;
        const double start = juce::Time::getMillisecondCounterHiRes();
        startMs = start;
        uint64_t frame = 0;
        while (! threadShouldExit())
        {
            for (int i = 0; i < block; ++i)
            {
                const double t = (double) (frame + (uint64_t) i) / rate;
                buf.setSample (0, i, (float) (0.5 * std::sin (2 * juce::MathConstants<double>::pi * 997.0 * t)));
                // right channel: a 5 ms burst every 2 s, used to measure the real latency DAW -> OBS side
                const uint64_t f = frame + (uint64_t) i, period = (uint64_t) (2.0 * rate);
                const bool burst = (f % period) < (uint64_t) (0.005 * rate);
                buf.setSample (1, i, burst ? (float) (0.5 * std::sin (2 * juce::MathConstants<double>::pi * 3000.0 * t)) : 0.0f);
            }
            plugin.processBlock (buf, midi);
            frame += (uint64_t) block;
            const double due = start + (double) frame / rate * 1000.0;
            const double wait = due - juce::Time::getMillisecondCounterHiRes();
            if (wait > 1.0) juce::Thread::sleep ((int) wait);
        }
    }
    juce::AudioPluginInstance& plugin;
    double rate; int block;
    std::atomic<double> startMs { 0.0 };
};

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (argv[i]);
    auto arg = [&] (const char* k, const juce::String& def) { const int i = args.indexOf (k); return i >= 0 && i + 1 < args.size() ? args[i + 1] : def; };
    const double seconds = arg ("--seconds", "60").getDoubleValue();
#if JUCE_WINDOWS
    const juce::String defPlugin = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getParentDirectory()
                                       .getChildFile ("Program Files/Common Files/VST3/streamm.vst3").getFullPathName();
    const juce::String defInput = "CABLE Output";
    const juce::String type = "Windows Audio";
#else
    const juce::String defPlugin = "/Library/Audio/Plug-Ins/VST3/streamm.vst3";
    const juce::String defInput = "streamm Audio";
    const juce::String type = "CoreAudio";
#endif
    juce::String pluginPath = arg ("--plugin", defPlugin);
    if (! juce::File (pluginPath).exists())
        pluginPath = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory).getChildFile ("../Program Files/Common Files/VST3/streamm.vst3").getFullPathName();
    const juce::String inputPart = arg ("--input", defInput);
    std::printf ("streamm : test de boucle reel (%.0f s)\nplugin : %s\n", seconds, pluginPath.toRawUTF8());

    // capture side of the virtual device
    juce::AudioDeviceManager dm;
    dm.initialise (2, 0, nullptr, false);
    dm.setCurrentAudioDeviceType (type, true);
    juce::String inputName;
    if (auto* t = dm.getCurrentDeviceTypeObject())
    {
        t->scanForDevices();
        for (auto& n : t->getDeviceNames (true)) if (n.containsIgnoreCase (inputPart)) inputName = n;
    }
    check (inputName.isNotEmpty(), "peripherique de capture trouve (comme OBS / Discord) : " + inputName);
    if (inputName.isEmpty()) return 1;
    juce::AudioDeviceManager::AudioDeviceSetup setup;
    dm.getAudioDeviceSetup (setup);
    setup.inputDeviceName = inputName; setup.outputDeviceName = {};
    setup.useDefaultInputChannels = true;
    const auto err = dm.setAudioDeviceSetup (setup, true);
    check (err.isEmpty() && dm.getCurrentAudioDevice() != nullptr, "capture ouverte " + err);

    // plugin
    juce::AudioPluginFormatManager fm;
    fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> types;
    juce::VST3PluginFormat().findAllTypesForFile (types, pluginPath);
    check (types.size() == 1, "streamm.vst3 installe et charge");
    if (types.isEmpty()) return 1;
    juce::String perr;
    const double dawRate = 48000; const int block = 512;
    auto plugin = fm.createPluginInstance (*types[0], dawRate, block, perr);
    plugin->setPlayConfigDetails (2, 2, dawRate, block);
    plugin->prepareToPlay (dawRate, block);
    for (auto* p : plugin->getParameters()) if (p->getName (64) == "Streaming") p->setValueNotifyingHost (1.0f);

    Recorder recorder;
    recorder.rec.setSize (2, (int) ((seconds + 20) * 192000));
    recorder.rec.clear();
    FakeDaw daw (*plugin, dawRate, block);
    daw.startThread (juce::Thread::Priority::highest);

    // the plugin starts the engine by itself (its timer runs on this message loop)
    juce::MessageManager::getInstance()->runDispatchLoopUntil (6000);
    recorder.pos = 0;
    dm.addAudioCallback (&recorder);
    const int total = (int) (seconds * 1000);
    for (int t = 0; t < total; t += 1000)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (1000);
        std::printf ("."); std::fflush (stdout);
    }
    std::printf ("\n");
    dm.removeAudioCallback (&recorder);
    daw.stopThread (2000);

    const double rate = recorder.rate;
    const int n = recorder.pos.load();
    check (n > (int) (rate * seconds * 0.95), "enregistrement : " + juce::String (n / rate, 1) + " s a " + juce::String (rate) + " Hz");

    // continuity: 20 ms windows
    const int win = (int) (rate / 50);
    int dropouts = 0, clicks = 0, lowSnr = 0, windows = 0;
    double minSnr = 1e9, sumW = 0;
    const double w0 = 2 * juce::MathConstants<double>::pi * 997.0 / rate;
    const float* x = recorder.rec.getReadPointer (0);
    for (int s = 0; s + win <= n; s += win)
    {
        double e = 0;
        for (int i = 0; i < win; ++i) e += (double) x[s + i] * x[s + i];
        const double rms = std::sqrt (e / win);
        ++windows;
        if (rms < 0.3) { ++dropouts; continue; }       // expected 0.354
        double wFound = w0;
        const double snr = bestSnr (x + s, win, w0, &wFound);
        sumW += wFound;
        minSnr = std::min (minSnr, snr);
        if (snr < 60) ++lowSnr;
        double worst = 0;
        for (int i = s + 1; i + 1 < s + win; ++i) worst = std::max (worst, std::abs ((double) x[i + 1] - 2.0 * x[i] + x[i - 1]));
        if (worst > 0.5 * w0 * w0 * 1.05) ++clicks;
    }
    const double freq = sumW / std::max (1, windows - dropouts) * rate / (2 * juce::MathConstants<double>::pi);
    check (dropouts == 0, "aucune coupure : " + juce::String (dropouts) + " fenetre(s) de 20 ms silencieuse(s) sur " + juce::String (windows));
    check (clicks == 0, "aucun clic / craquement : " + juce::String (clicks) + " fenetre(s) avec discontinuite");
    check (lowSnr == 0, "qualite : SNR minimal " + juce::String (minSnr, 1) + " dB par fenetre de 20 ms (voie gauche, 997 Hz)");
    check (std::abs (freq - 997.0) < 0.5, "hauteur : " + juce::String (freq, 3) + " Hz mesures pour 997 Hz");

    // latency: burst onsets on the right channel
    {
        const float* r = recorder.rec.getReadPointer (1);
        juce::Array<double> lat;
        int i = 0;
        while (i < n)
        {
            if (std::abs (r[i]) > 0.1f)
            {
                const double tMs = recorder.firstMs.load() + 1000.0 * i / rate;
                const double k = std::floor ((tMs - daw.startMs.load()) / 2000.0);
                lat.add (tMs - (daw.startMs.load() + k * 2000.0));
                i += (int) (rate * 0.5);
            }
            else ++i;
        }
        lat.sort();
        const double med = lat.isEmpty() ? -1.0 : lat[lat.size() / 2];
        check (! lat.isEmpty() && med > 0.0 && med < 200.0,
               "latence reelle DAW -> capture (cote OBS / Discord) : mediane " + juce::String (med, 1) + " ms sur " + juce::String (lat.size())
               + " mesures (min " + juce::String (lat.isEmpty() ? 0.0 : lat.getFirst(), 1) + ", max " + juce::String (lat.isEmpty() ? 0.0 : lat.getLast(), 1) + ")");
    }

    plugin->releaseResources();
    plugin.reset();
    std::printf ("\n%d verifications passees, %d echecs\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
