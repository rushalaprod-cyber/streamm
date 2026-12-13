// streamm : the plugin sources compiled directly (no host wrapper) to check what a host wrapper hides:
// 0 allocation in processBlock, and a picture of the interface in its main states.

#include "../plugin/PluginProcessor.h"
#include "../plugin/PluginEditor.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

static std::atomic<long long> gAllocs { 0 };
static std::atomic<bool> gCount { false };
void* operator new (std::size_t n)
{
    if (gCount.load (std::memory_order_relaxed)) gAllocs.fetch_add (1);
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void* operator new[] (std::size_t n) { return operator new (n); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }

static int gPass = 0, gFail = 0;
static void check (bool ok, const juce::String& what)
{
    std::printf ("%s  %s\n", ok ? "ok   " : "ECHEC", what.toRawUTF8());
    std::fflush (stdout);
    (ok ? gPass : gFail)++;
}

static void snapshot (juce::Component& c, const juce::String& name)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    auto f = juce::File::getCurrentWorkingDirectory().getChildFile (name);
    f.deleteFile();
    juce::FileOutputStream os (f);
    check (img.isValid() && juce::PNGImageFormat().writeImageToStream (img, os), "capture " + f.getFullPathName());
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    std::printf ("streamm : processBlock sans allocation + captures de l'interface\n");

    StreammProcessor p;
    p.setPlayConfigDetails (2, 2, 48000, 256);
    p.prepareToPlay (48000, 256);
    p.params.getParameter ("stream")->setValueNotifyingHost (1.0f);
    juce::AudioBuffer<float> buf (2, 256);
    juce::AudioBuffer<double> dbuf (2, 256);
    juce::MidiBuffer midi;
    for (int i = 0; i < 256; ++i) { buf.setSample (0, i, 0.8f * std::sin (i * 0.05f)); buf.setSample (1, i, 1.2f * std::sin (i * 0.07f)); }
    p.processBlock (buf, midi);    // first block: fade-in starts

    gAllocs = 0; gCount = true;
    for (int b = 0; b < 2000; ++b)
    {
        if (b == 500) p.params.getParameter ("level")->setValueNotifyingHost (0.3f);
        if (b == 1000) p.params.getParameter ("stream")->setValueNotifyingHost (0.0f);
        if (b == 1200) p.params.getParameter ("stream")->setValueNotifyingHost (1.0f);
        if (b == 1500) p.params.getParameter ("channels")->setValueNotifyingHost (1.0f);
        p.processBlock (buf, midi);
        p.processBlock (dbuf, midi);
    }
    gCount = false;
    check (gAllocs.load() == 0, "0 allocation memoire dans processBlock (float et double, niveau, ON/OFF, canaux) : "
                                    + juce::String (gAllocs.load()));

    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    ed->setVisible (true);
    for (int i = 0; i < 40; ++i)   // let the meters move (editor timer)
    {
        p.processBlock (buf, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
    }
    snapshot (*ed, "streamm-ui.png");
    for (auto* c : ed->getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (c))
            if (b->getButtonText().contains ("avanc")) b->triggerClick();
    juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
    check (ed->getHeight() > 400, "reglages avances depliables (hauteur " + juce::String (ed->getHeight()) + ")");
    snapshot (*ed, "streamm-ui-avance.png");
    ed.reset();
    p.releaseResources();

    std::printf ("\n%d verifications passees, %d echecs\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
