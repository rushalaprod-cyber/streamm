// streamm Engine : small background application (tray / menu bar) that receives the streams of the plugin
// instances and plays them on the virtual audio device.

#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "EngineCore.h"

#define FR(text) juce::String::fromUTF8 (text)

namespace
{
    const juce::Colour kBg (0xff000000), kPanel (0xff0b0b0d), kEdge (0xff232328), kText (0xffecebef),
                       kDim (0xff8a8a94), kAccent (0xffff2d55), kOk (0xff86f25a), kWarn (0xffd6b26c);

    [[maybe_unused]] juce::Image makeIcon (bool live)
    {
        juce::Image img (juce::Image::ARGB, 64, 64, true);
        juce::Graphics g (img);
        g.setColour (kBg);
        g.fillEllipse (2, 2, 60, 60);
        g.setColour (live ? kAccent : kDim);
        g.drawEllipse (6, 6, 52, 52, 5.0f);
        g.fillEllipse (24, 24, 16, 16);
        return img;
    }
}

class EngineWindowContent : public juce::Component, private juce::Timer
{
public:
    explicit EngineWindowContent (EngineCore& c) : core (c)
    {
        for (auto* l : { &status, &device, &streams })
        {
            addAndMakeVisible (*l);
            l->setColour (juce::Label::textColourId, kText);
            l->setJustificationType (juce::Justification::topLeft);
            l->setFont (juce::Font (juce::FontOptions (13.0f)));
        }
        streams.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        addAndMakeVisible (deviceButton);
        deviceButton.onClick = [this] { showDeviceSettings(); };
        addAndMakeVisible (quitButton);
        quitButton.onClick = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        setSize (520, 340);
        startTimerHz (4);
        timerCallback();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (kBg);
        g.setColour (kText);
        g.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
        g.drawText ("streamm engine", 16, 10, 300, 28, juce::Justification::centredLeft);
        g.setColour (core.isDeviceOpen() ? kOk : kWarn);
        g.fillEllipse ((float) getWidth() - 28.0f, 20.0f, 10.0f, 10.0f);
        g.setColour (kPanel);
        g.fillRoundedRectangle (12, 46, (float) getWidth() - 24, (float) getHeight() - 100, 6.0f);
        g.setColour (kEdge);
        g.drawRoundedRectangle (12.5f, 46.5f, (float) getWidth() - 25, (float) getHeight() - 101, 6.0f, 1.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (24).withTrimmedTop (34);
        auto buttons = r.removeFromBottom (30);
        quitButton.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (8);
        deviceButton.setBounds (buttons.removeFromRight (190));
        r.removeFromBottom (12);
        device.setBounds (r.removeFromTop (22));
        status.setBounds (r.removeFromTop (78));
        streams.setBounds (r);
    }

private:
    void timerCallback() override
    {
        device.setText (FR ("Sortie : ") + core.getDeviceName(), juce::dontSendNotification);
        status.setText (core.getStatusText(), juce::dontSendNotification);
        auto list = core.getStreamsText();
        streams.setText (list.isEmpty() ? FR ("Aucune instance de streamm ouverte dans un DAW.") : FR ("Instances :\n") + list.joinIntoString ("\n"),
                         juce::dontSendNotification);
        repaint (getWidth() - 34, 14, 24, 24);
    }

    void showDeviceSettings()
    {
        auto* sel = new juce::AudioDeviceSelectorComponent (core.getDeviceManager(), 0, 0, 1, 8, false, false, false, false);
        sel->setSize (480, 320);
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (sel);
        o.dialogTitle = FR ("Périphérique de sortie de streamm");
        o.dialogBackgroundColour = kPanel;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    EngineCore& core;
    juce::Label status, device, streams;
    juce::TextButton deviceButton { FR ("Choisir le périphérique…") }, quitButton { FR ("Quitter le moteur") };
};

class EngineWindow : public juce::DocumentWindow
{
public:
    explicit EngineWindow (EngineCore& c) : DocumentWindow ("streamm engine", kBg, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new EngineWindowContent (c), true);
        setResizable (false, false);
        centreWithSize (getWidth(), getHeight());
    }
    void closeButtonPressed() override { setVisible (false); }   // keeps running in the tray / menu bar
};

#if JUCE_WINDOWS || JUCE_MAC
class TrayIcon : public juce::SystemTrayIconComponent, private juce::Timer
{
public:
    TrayIcon (EngineCore& c, std::function<void()> show) : core (c), onShow (std::move (show))
    {
        setIconImage (makeIcon (false), makeIcon (false));
        setIconTooltip ("streamm engine");
        startTimer (1000);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        juce::PopupMenu m;
        m.addSectionHeader ("streamm engine");
        m.addItem (FR ("Afficher la fenêtre"), [this] { onShow(); });
        m.addSeparator();
        m.addItem (FR ("Quitter le moteur"), [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); });
        (void) e;
       #if JUCE_MAC
        showDropdownMenu (m);
       #else
        m.showMenuAsync (juce::PopupMenu::Options());
       #endif
    }
private:
    void timerCallback() override
    {
        const bool live = core.getStatusText().startsWith (FR ("Diffusion"));
        if (live != wasLive) { wasLive = live; setIconImage (makeIcon (live), makeIcon (live)); }
    }
    EngineCore& core;
    std::function<void()> onShow;
    bool wasLive = false;
};
#endif

class StreammEngineApp : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "streamm Engine"; }
    const juce::String getApplicationVersion() override { return STREAMM_VERSION; }
    bool moreThanOneInstanceAllowed() override { return false; }   // one engine per user session

    void initialise (const juce::String& commandLine) override
    {
        if (commandLine.contains ("--selftest")) { runSelfTest(); return; }

        const bool autoLaunched = commandLine.contains ("--auto");
        core = std::make_unique<EngineCore> (autoLaunched);
        juce::String err;
        if (! core->start (err))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "streamm engine", err);
            return;
        }
        core->onIdleQuit = [this] { systemRequestedQuit(); };
        window = std::make_unique<EngineWindow> (*core);
#if JUCE_WINDOWS || JUCE_MAC
        tray = std::make_unique<TrayIcon> (*core, [this] { window->setVisible (true); window->toFront (true); });
#endif
        // started by the plugin: stay discreet (tray / menu bar), unless the virtual device is missing
        window->setVisible (! autoLaunched || ! core->hasVirtualDevice());
    }

    void shutdown() override
    {
#if JUCE_WINDOWS || JUCE_MAC
        tray.reset();
#endif
        window.reset();
        if (core != nullptr) core->stop();
        core.reset();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        // the plugin asks for an engine that already runs: nothing to do; a user launch shows the window
        if (! commandLine.contains ("--auto") && window != nullptr) { window->setVisible (true); window->toFront (true); }
    }

    void systemRequestedQuit() override { quit(); }

private:
    void runSelfTest()
    {
        // used by the automated builds: the binary starts, the shared memory works, audio types are listed
        int rc = 0;
        juce::String report;
        streamm::SharedMemory m;
        std::string e;
       #if JUCE_WINDOWS
        const char* testName = "Local\\streamm.selftest";
       #else
        const char* testName = "/streamm.selftest";
       #endif
        if (! m.open (testName, streamm::kSharedBytes, e)) { report << "memoire partagee: ECHEC " << e << "\n"; rc = 1; }
        else
        {
            const char* msg = nullptr;
            if (streamm::attachHeader (m.data(), m.size(), &msg) == nullptr) { report << "en-tete: ECHEC\n"; rc = 1; }
            else report << "memoire partagee: ok (" << (juce::int64) streamm::kSharedBytes << " octets)\n";
            m.close();
            streamm::SharedMemory::unlinkName (testName);
        }
        juce::AudioDeviceManager dm;
        juce::OwnedArray<juce::AudioIODeviceType> types;
        dm.createAudioDeviceTypes (types);
        for (auto* t : types)
        {
            t->scanForDevices();
            report << "type audio: " << t->getTypeName() << " - " << t->getDeviceNames (false).joinIntoString (" | ") << "\n";
        }
        report << "type prefere: " << EngineCore::preferredDeviceType() << "\n";
        std::printf ("%s", report.toRawUTF8());
        std::fflush (stdout);
        // a Windows GUI program has no console: the report is also written next to the working directory
        juce::File::getCurrentWorkingDirectory().getChildFile ("streamm-engine-selftest.txt").replaceWithText (report);
        setApplicationReturnValue (rc);
        quit();
    }

    std::unique_ptr<EngineCore> core;
    std::unique_ptr<EngineWindow> window;
#if JUCE_WINDOWS || JUCE_MAC
    std::unique_ptr<TrayIcon> tray;
#endif
};

START_JUCE_APPLICATION (StreammEngineApp)
