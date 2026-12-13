// streamm : loads the compiled streamm.vst3 in a real VST3 host (JUCE's VST3 hosting) and checks that
//  - the DAW signal passes through bit-exact (nothing added, nothing removed, latency 0),
//  - the signal received through the shared memory is the signal of the master (bit-exact at 0 dB),
//  - the engine pipeline plays it with the expected quality,
//  - several instances coexist, streaming ON/OFF never touches the DAW signal,
//  - the editor opens, processBlock is cheap.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "streamm/Protocol.h"
#include "streamm/SharedMemory.h"
#include "streamm/StreamPipeline.h"

#include <cmath>
#include <cstdio>

static int gPass = 0, gFail = 0;
static void check (bool ok, const juce::String& what)
{
    std::printf ("%s  %s\n", ok ? "ok   " : "ECHEC", what.toRawUTF8());
    std::fflush (stdout);
    (ok ? gPass : gFail)++;
}

static juce::AudioProcessorParameter* findParam (juce::AudioPluginInstance& p, const juce::String& name)
{
    for (auto* prm : p.getParameters())
        if (prm->getName (64) == name) return prm;
    return nullptr;
}

struct Shared
{
    streamm::SharedMemory shm;
    streamm::Header* h = nullptr;
    Shared()
    {
        std::string e;
        if (shm.open (streamm::sharedMemoryName(), streamm::kSharedBytes, e))
            h = streamm::attachHeader (shm.data(), shm.size(), nullptr);
    }
    /** slots claimed by this process (the plugin is loaded in-process) */
    juce::Array<int> mySlots() const
    {
        juce::Array<int> r;
        if (h == nullptr) return r;
        for (int i = 0; i < streamm::kMaxSlots; ++i)
            if (h->slots[i].state.load() == streamm::slotActive && h->slots[i].ownerPid.load() == streamm::currentPid())
                r.add (i);
        return r;
    }
};

static std::unique_ptr<juce::AudioPluginInstance> load (juce::AudioPluginFormatManager& fm, const juce::PluginDescription& d,
                                                        double rate, int block, juce::String& err)
{
    return fm.createPluginInstance (d, rate, block, err);
}

static double sineSnr (const float* y, int n, double w)
{
    double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0;
    for (int i = 0; i < n; ++i)
    {
        const double s = std::sin (w * i), c = std::cos (w * i);
        ss += s * s; cc += c * c; sc += s * c; ys += y[i] * s; yc += y[i] * c;
    }
    const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
    double se = 0, re = 0;
    for (int i = 0; i < n; ++i)
    {
        const double f = a * std::sin (w * i) + b * std::cos (w * i);
        se += f * f; re += (y[i] - f) * (y[i] - f);
    }
    return 10 * std::log10 (se / std::max (re, 1e-30));
}

static void run (const juce::String& path)
{
    juce::AudioPluginFormatManager fm;
    fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> types;
    juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile (types, path);
    check (types.size() == 1, "streamm.vst3 reconnu par l'hote VST3 (" + path + ")");
    if (types.isEmpty()) return;
    const auto desc = *types[0];
    check (desc.name == "streamm" && ! desc.isInstrument, "nom « streamm », effet audio (insert de master)");

    Shared sh;
    check (sh.h != nullptr, "memoire partagee du plugin accessible depuis un autre composant (moteur)");
    if (sh.h == nullptr) return;

    for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        juce::String err;
        auto p = load (fm, desc, rate, 512, err);
        if (p == nullptr) { check (false, "chargement a " + juce::String (rate) + " Hz : " + err); continue; }
        p->setPlayConfigDetails (2, 2, rate, 512);
        p->prepareToPlay (rate, 512);
        check (p->getLatencySamples() == 0, "latence declaree 0 a " + juce::String (rate / 1000.0, 1) + " kHz");

        auto slots = sh.mySlots();
        const int slot = slots.isEmpty() ? -1 : slots.getLast();
        auto* streamP = findParam (*p, "Streaming");
        if (streamP != nullptr) streamP->setValueNotifyingHost (1.0f);

        auto& s = sh.h->slots[juce::jmax (0, slot)];
        const uint64_t start = s.writePos.load();
        juce::AudioBuffer<float> buf (2, 512), ref (2, 512);
        juce::MidiBuffer midi;
        bool passExact = true, streamExact = true;
        uint64_t frame = 0, rampFrames = (uint64_t) std::ceil (rate * 0.010) + 3 * 512;   // the parameter reaches the plugin within the next blocks
        std::vector<float> rd (512 * 2);
        double worstUs = 0, totalUs = 0;
        const int blocks = (int) (rate * 3.0 / 512);
        for (int b = 0; b < blocks; ++b)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i)
                {
                    const double t = (double) (frame + (uint64_t) i) / rate;
                    // includes > 0 dBFS peaks: nothing must clip
                    const float v = (float) (1.4 * std::sin (2 * juce::MathConstants<double>::pi * (c == 0 ? 1000.0 : 1500.0) * t));
                    buf.setSample (c, i, v); ref.setSample (c, i, v);
                }
            const auto t0 = juce::Time::getHighResolutionTicks();
            p->processBlock (buf, midi);
            const double us = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1e6;
            worstUs = juce::jmax (worstUs, us); totalUs += us;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i)
                    passExact &= buf.getSample (c, i) == ref.getSample (c, i);
            if (slot >= 0)
            {
                streamm::readRing (s, start + frame, 512, rd.data(), 2, 2);
                for (int i = 0; i < 512; ++i)
                    if (frame + (uint64_t) i >= rampFrames)   // after the 10 ms fade-in of the stream
                        for (int c = 0; c < 2; ++c)
                            if (rd[(size_t) i * 2 + (size_t) c] != ref.getSample (c, i))
                            {
                                if (streamExact) std::printf ("  premier ecart : trame %llu voie %d : %.9g au lieu de %.9g\n",
                                                              (unsigned long long) (frame + (uint64_t) i), c, rd[(size_t) i * 2 + (size_t) c], ref.getSample (c, i));
                                streamExact = false;
                            }
            }
            frame += 512;
        }
        const juce::String r = juce::String (rate / 1000.0, 1) + " kHz";
        check (passExact, "signal du DAW inchange (bit-exact) a " + r + ", crete 1,4 (+2,9 dBFS) non ecretee");
        check (slot >= 0 && s.writePos.load() - start == frame && streamExact,
               "flux recu = signal du master (bit-exact apres le fondu d'entree de 10 ms) a " + r);
        check (s.sampleRate.load() == (uint32_t) rate && s.numChannels.load() == 2, "format annonce au moteur : " + r + ", 2 voies");
        const double cpu = totalUs / (3.0 * 1e6) * 100.0;
        check (cpu < 1.0, "CPU du plugin a " + r + " : " + juce::String (cpu, 4) + " % d'un coeur, pire bloc " + juce::String (worstUs, 1) + " us");
        p->releaseResources();
    }

    // ---- level, OFF / ON without touching the DAW, two instances, pipeline
    {
        juce::String err;
        auto a = load (fm, desc, 48000, 480, err);
        auto b = load (fm, desc, 48000, 480, err);
        check (a != nullptr && b != nullptr, "deux instances chargees en meme temps");
        if (a == nullptr || b == nullptr) return;
        a->setPlayConfigDetails (2, 2, 48000, 480); a->prepareToPlay (48000, 480);
        b->setPlayConfigDetails (2, 2, 48000, 480); b->prepareToPlay (48000, 480);
        const auto slots = sh.mySlots();
        check (slots.size() == 2, "chaque instance a son propre flux (" + juce::String (slots.size()) + " flux)");
        findParam (*a, "Streaming")->setValueNotifyingHost (1.0f);
        findParam (*b, "Streaming")->setValueNotifyingHost (1.0f);
        auto* level = findParam (*a, "Niveau du stream");
        check (level != nullptr, "parametre de niveau du stream present");
        if (level != nullptr) level->setValueNotifyingHost (level->getValueForText ("-6.0"));

        streamm::StreamPipeline pipe;
        pipe.prepare (sh.h, 48000, 480, 2);
        pipe.setTargetLatencyMs (30);
        // which slot is instance a? the one whose writePos moves when only a processes
        juce::AudioBuffer<float> buf (2, 480);
        juce::MidiBuffer midi;
        const uint64_t w0 = sh.h->slots[slots[0]].writePos.load();
        buf.clear(); a->processBlock (buf, midi);
        const int slotA = sh.h->slots[slots[0]].writePos.load() != w0 ? slots[0] : slots[1];
        pipe.setSlot (slotA);

        std::vector<float> out0 ((size_t) 48000 * 4), out1 ((size_t) 48000 * 4);
        uint64_t frame = 0;
        bool bOk = true;
        for (int blk = 0; blk < 400; ++blk)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 480; ++i)
                    buf.setSample (c, i, (float) (0.5 * std::sin (2 * juce::MathConstants<double>::pi * 1000.0 * (double) (frame + (uint64_t) i) / 48000.0)));
            juce::AudioBuffer<float> copy (buf);
            a->processBlock (buf, midi);
            b->processBlock (copy, midi);
            bOk &= copy.getSample (0, 100) == buf.getSample (0, 100);
            float* o[2] = { out0.data() + blk * 480, out1.data() + blk * 480 };
            pipe.process (o, 2, 480);
            frame += 480;
        }
        const int from = 48000 * 2, n = 48000;
        double snr = -1e9;
        {   // best fit within +-0.1 % (clock correction)
            const double w0 = 2 * juce::MathConstants<double>::pi * 1000.0 / 48000.0;
            double lo = w0 * 0.999, hi = w0 * 1.001;
            for (int it = 0; it < 60; ++it)
            {
                const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
                if (sineSnr (out0.data() + from, n, m1) < sineSnr (out0.data() + from, n, m2)) lo = m1; else hi = m2;
            }
            snr = sineSnr (out0.data() + from, n, 0.5 * (lo + hi));
        }
        float pk = 0;
        for (int i = from; i < from + n; ++i) pk = juce::jmax (pk, std::abs (out0[(size_t) i]));
        check (pipe.stats().state.load() == streamm::StreamPipeline::playing && pipe.stats().underruns.load() == 0,
               "plugin -> moteur : flux joue sans coupure (" + juce::String (pipe.stats().latencyMs.load(), 1) + " ms tamponnes)");
        int zc = 0;
        for (int i = from + 1; i < from + n; ++i) if ((out0[(size_t) i - 1] < 0) != (out0[(size_t) i] < 0)) ++zc;
        std::printf ("(passages par zero sur 1 s : %d, attendu 2000)\n", zc);
        check (snr > 90.0, "qualite en sortie du moteur : SNR " + juce::String (snr, 1) + " dB (sinus 1 kHz)");
        check (std::abs (juce::Decibels::gainToDecibels (pk / 0.5f) + 6.0f) < 0.05f,
               "niveau du stream -6 dB applique au stream seulement : " + juce::String (juce::Decibels::gainToDecibels (pk / 0.5f), 2) + " dB");
        check (bOk, "les deux instances ne se perturbent pas");

        // streaming OFF: DAW untouched, engine goes silent
        findParam (*a, "Streaming")->setValueNotifyingHost (0.0f);
        bool exact = true;
        for (int blk = 0; blk < 60; ++blk)
        {
            for (int i = 0; i < 480; ++i) { buf.setSample (0, i, 0.3f); buf.setSample (1, i, -0.3f); }
            a->processBlock (buf, midi);
            exact &= buf.getSample (0, 7) == 0.3f && buf.getSample (1, 400) == -0.3f;
            float* o[2] = { out0.data(), out1.data() };
            pipe.process (o, 2, 480);
        }
        check (exact && pipe.stats().state.load() != streamm::StreamPipeline::playing,
               "streaming coupe : le DAW continue sans changement, le moteur passe au silence");
        findParam (*a, "Streaming")->setValueNotifyingHost (1.0f);
        for (int blk = 0; blk < 60; ++blk)
        {
            buf.clear(); a->processBlock (buf, midi);
            float* o[2] = { out0.data(), out1.data() };
            pipe.process (o, 2, 480);
        }
        check (pipe.stats().state.load() == streamm::StreamPipeline::playing, "streaming relance : diffusion reprise sans relancer le DAW");

        // state save / restore
        juce::MemoryBlock state;
        a->getStateInformation (state);
        b->setStateInformation (state.getData(), (int) state.getSize());
        check (findParam (*b, "Streaming")->getValue() > 0.5f && std::abs (findParam (*b, "Niveau du stream")->getValue() - level->getValue()) < 1e-4f,
               "etat sauvegarde dans la session et relu");

        // editor
        if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr)
        {
            std::unique_ptr<juce::AudioProcessorEditor> ed (a->createEditorIfNeeded());
            check (ed != nullptr && ed->getWidth() >= 500 && ed->getHeight() >= 300,
                   "interface ouverte (" + juce::String (ed != nullptr ? ed->getWidth() : 0) + " x " + juce::String (ed != nullptr ? ed->getHeight() : 0) + ")");
            if (ed != nullptr)
            {
                auto img = ed->createComponentSnapshot (ed->getLocalBounds());
                const auto f = juce::File::getCurrentWorkingDirectory().getChildFile ("streamm-ui.png");
                f.deleteFile();
                juce::FileOutputStream os (f);
                juce::PNGImageFormat().writeImageToStream (img, os);
                check (img.isValid(), "capture de l'interface : " + f.getFullPathName());
            }
        }
        else std::printf ("(pas d'ecran : test de l'interface ignore)\n");

        a->releaseResources(); b->releaseResources();
        a.reset(); b.reset();
        check (sh.mySlots().isEmpty(), "flux liberes quand les instances sont retirees");
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    juce::String path = argc > 1 ? juce::String (argv[1]) : juce::String (STREAMM_VST3_PATH);
    std::printf ("streamm : test dans un hote VST3 reel\n");
    run (path);
    std::printf ("\n%d verifications passees, %d echecs\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
