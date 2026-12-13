#include "PluginEditor.h"

#include <cmath>

#define FR(text) juce::String::fromUTF8 (text)

using namespace streamm_ui;

namespace
{
    constexpr int kW = 640, kH = 360, kAdvH = 96;
    const juce::uint32 kRates[] = { 0, 44100, 48000, 88200, 96000, 176400, 192000 };
    const int kBuffers[] = { 0, 15, 30, 60, 120 };

    float toDb (float lin) { return lin > 1.0e-5f ? 20.0f * std::log10 (lin) : -100.0f; }

    void styleLabel (juce::Label& l, Palette& p, float size, bool dim = true, juce::Justification j = juce::Justification::centredLeft)
    {
        l.setFont (juce::Font (juce::FontOptions (size)));
        l.setColour (juce::Label::textColourId, dim ? p.dim : p.text);
        l.setJustificationType (j);
        l.setInterceptsMouseClicks (false, false);
        l.setMinimumHorizontalScale (0.8f);
    }
}

//==============================================================================
LookAndFeel::LookAndFeel (Palette& p) : pal (p)
{
    setColour (juce::ComboBox::textColourId, p.text);
    setColour (juce::ComboBox::arrowColourId, p.dim);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff0e0e11));
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.accent.withAlpha (0.35f));
    setColour (juce::PopupMenu::highlightedTextColourId, p.text);
    setColour (juce::TextButton::textColourOffId, p.dim);
    setColour (juce::TextButton::textColourOnId, p.text);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (juce::Colour (0xff0e0e11));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (box.isMouseOver (true) ? pal.accent.withAlpha (0.8f) : juce::Colour (0xff2e2e35));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
    juce::Path arrow;
    const float ax = (float) w - 14.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3);
    g.setColour (pal.dim);
    g.fillPath (arrow);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (6, 0, box.getWidth() - 26, box.getHeight());
    label.setFont (getComboBoxFont (box));
    label.setMinimumHorizontalScale (1.0f);
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (juce::Colour (0xff0e0e11).brighter (over ? 0.25f : 0.0f));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (over ? pal.accent.withAlpha (0.7f) : juce::Colour (0xff2e2e35));
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                    juce::Slider::SliderStyle, juce::Slider&)
{
    const float cy = (float) y + (float) h * 0.5f;
    const auto track = juce::Rectangle<float> ((float) x, cy - 3.0f, (float) w, 6.0f);
    g.setColour (pal.track);
    g.fillRoundedRectangle (track, 3.0f);
    g.setColour (pal.accent.withAlpha (0.85f));
    g.fillRoundedRectangle (track.withRight (pos), 3.0f);
    g.setColour (pal.text);
    g.fillEllipse (pos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
}

//==============================================================================
void StreamButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto b = getLocalBounds().toFloat();
    const float d = juce::jmin (b.getWidth(), b.getHeight()) - 8.0f;
    const auto c = b.withSizeKeepingCentre (d, d);
    const bool on = getToggleState();

    if (on)
    {
        const float glow = live ? 0.35f + 0.25f * std::sin (pulse) : 0.18f;
        g.setColour (pal.accent.withAlpha (glow));
        g.fillEllipse (c.expanded (4.0f));
    }
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3a42).brighter (over ? 0.15f : 0.0f), c.getX(), c.getY(),
                                             juce::Colour (0xff0c0c0e), c.getRight(), c.getBottom(), false));
    g.fillEllipse (c);
    g.setColour (on ? pal.accent : juce::Colour (0xff2c2c33));
    g.drawEllipse (c.reduced (1.5f), 3.0f);

    // power symbol
    const auto ic = c.withSizeKeepingCentre (d * 0.30f, d * 0.30f).translated (0.0f, -d * 0.06f);
    juce::Path p;
    p.addCentredArc (ic.getCentreX(), ic.getCentreY(), ic.getWidth() * 0.5f, ic.getHeight() * 0.5f, 0.0f,
                     juce::MathConstants<float>::pi * 0.2f, juce::MathConstants<float>::pi * 1.8f, true);
    p.startNewSubPath (ic.getCentreX(), ic.getY() - 3.0f);
    p.lineTo (ic.getCentreX(), ic.getCentreY());
    g.setColour (on ? pal.text : pal.dim);
    g.strokePath (p, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    g.drawText (on ? "ON AIR" : "OFF", c.withTrimmedTop (d * 0.72f).toNearestInt(), juce::Justification::centredTop);
}

//==============================================================================
void StereoMeter::push (int ch, float peak, float rms, bool clipped)
{
    const float pdb = toDb (peak), rdb = toDb (rms);
    peakDisp[ch] = pdb > peakDisp[ch] ? pdb : juce::jmax (pdb, peakDisp[ch] - 1.2f);    // ~36 dB/s fall
    rmsDisp[ch] = rdb > rmsDisp[ch] ? rmsDisp[ch] + 0.5f * (rdb - rmsDisp[ch]) : juce::jmax (rdb, rmsDisp[ch] - 0.8f);
    if (pdb >= holdDb[ch]) { holdDb[ch] = pdb; holdFrames[ch] = 60; }
    else if (--holdFrames[ch] < 0) holdDb[ch] = juce::jmax (-100.0f, holdDb[ch] - 0.6f);
    clip[ch] = clipped;
    repaint();
}

void StereoMeter::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float ledH = 10.0f, scaleW = 26.0f;
    const float barW = (b.getWidth() - scaleW - 6.0f) * 0.5f;
    const float top = b.getY() + ledH + 8.0f, bottom = b.getBottom() - 6.0f;
    auto yOf = [&] (float db) { return juce::jmap (juce::jlimit (-60.0f, 6.0f, db), -60.0f, 6.0f, bottom, top); };

    for (int ch = 0; ch < 2; ++ch)
    {
        const float x = b.getX() + (float) ch * (barW + 6.0f);
        const auto bar = juce::Rectangle<float> (x, top, barW, bottom - top);
        g.setColour (pal.track);
        g.fillRoundedRectangle (bar, 2.0f);
        // RMS body, peak line
        const float yr = yOf (rmsDisp[ch]), yp = yOf (peakDisp[ch]);
        juce::ColourGradient grad (pal.ok, 0, bottom, pal.accent, 0, top, false);
        grad.addColour (juce::jmap (-12.0f, -60.0f, 6.0f, 0.0f, 1.0f), pal.ok);
        grad.addColour (juce::jmap (-3.0f, -60.0f, 6.0f, 0.0f, 1.0f), pal.warn);
        g.setGradientFill (grad);
        g.fillRect (bar.withTop (yr));
        g.setColour (pal.text.withAlpha (0.85f));
        g.fillRect (x, yp - 1.0f, barW, 2.0f);
        g.setColour (pal.text.withAlpha (0.6f));
        const float yh = yOf (holdDb[ch]);
        g.fillRect (x, yh - 0.5f, barW, 1.0f);
        // clip LED
        g.setColour (clip[ch] ? pal.accent : pal.track);
        g.fillRoundedRectangle (x, b.getY(), barW, ledH, 2.0f);
    }
    // scale
    g.setFont (juce::Font (juce::FontOptions (9.5f)));
    g.setColour (pal.dim);
    const float sx = b.getRight() - scaleW;
    for (float db : { 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -36.0f, -48.0f, -60.0f })
    {
        const float y = yOf (db);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (sx, y - 6.0f, scaleW, 12.0f), juce::Justification::centredRight);
        const bool zero = juce::exactlyEqual (db, 0.0f);
        g.setColour (zero ? pal.dim : pal.edge);
        g.fillRect (b.getX(), y, barW * 2.0f + 6.0f, zero ? 1.0f : 0.5f);
        g.setColour (pal.dim);
    }
}

//==============================================================================
StreammEditor::StreammEditor (StreammProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      streamAttach (p.params, "stream", streamButton),
      levelAttach (p.params, "level", levelSlider)
{
    setLookAndFeel (&lnf);

    skin.addColour ("accent", "Accent", pal.accent);
    skin.addColour ("background", "Fond", pal.bg);
    skin.addFont ("main", "Police");
    skin.onChange = [this]
    {
        pal.accent = skin.colour ("accent");
        pal.bg = skin.colour ("background");
        repaint();
    };

    addAndMakeVisible (streamButton);
    streamButton.setTooltip (FR ("Active / coupe l'envoi du son vers OBS, Discord… La lecture du DAW n'est jamais interrompue."));
    for (auto* l : { &engineLabel, &broadcastLabel, &errorLabel, &peakLabel, &levelLabel, &destHint,
                     &rateLabel, &bufferLabel, &sourceLabel, &channelsLabel, &advancedText })
        addAndMakeVisible (*l);
    styleLabel (engineLabel, pal, 12.5f, false);
    styleLabel (broadcastLabel, pal, 12.5f, false);
    styleLabel (errorLabel, pal, 11.0f);
    errorLabel.setColour (juce::Label::textColourId, pal.warn);
    styleLabel (peakLabel, pal, 11.0f, true, juce::Justification::centred);
    styleLabel (levelLabel, pal, 11.0f);
    styleLabel (destHint, pal, 11.0f, true, juce::Justification::topLeft);
    styleLabel (rateLabel, pal, 11.0f); rateLabel.setText (FR ("Fréquence de sortie"), juce::dontSendNotification);
    styleLabel (bufferLabel, pal, 11.0f); bufferLabel.setText ("Buffer", juce::dontSendNotification);
    styleLabel (sourceLabel, pal, 11.0f); sourceLabel.setText (FR ("Flux diffusé"), juce::dontSendNotification);
    styleLabel (channelsLabel, pal, 11.0f); channelsLabel.setText ("Canaux", juce::dontSendNotification);
    styleLabel (advancedText, pal, 11.0f, true, juce::Justification::topLeft);
    advancedText.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain)));

    meter.onReset = [this] { for (auto& m : proc.meters) m.clipped = false; };
    meter.setTooltip (FR ("Clic : remise à zéro des voyants de saturation"));
    addAndMakeVisible (meter);

    levelSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    levelSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    levelSlider.setDoubleClickReturnValue (true, 0.0);
    levelSlider.setTooltip (FR ("Niveau envoyé au stream uniquement (le son du DAW ne change pas). Double-clic : 0 dB"));
    addAndMakeVisible (levelSlider);

    deviceBox.setTextWhenNothingSelected (FR ("Automatique (périphérique virtuel)"));
    deviceBox.setTooltip (FR ("Sortie du moteur streamm. OBS et Discord écoutent ce périphérique."));
    deviceBox.onChange = [this]
    {
        const int id = deviceBox.getSelectedId();
        const juce::String name = id <= 1 ? juce::String() : deviceBox.getItemText (deviceBox.getSelectedItemIndex());
        sendRequest ([name] (streamm::Header& h) { h.requestedDevice.set (name.toRawUTF8()); });
    };
    addAndMakeVisible (deviceBox);

    rateBox.addItem ("Comme la session", 1);
    rateBox.addItem ("44,1 kHz", 2);
    rateBox.addItem (FR ("48 kHz (OBS / Discord)"), 3);
    rateBox.addItem ("88,2 kHz", 4);
    rateBox.addItem ("96 kHz", 5);
    rateBox.addItem ("176,4 kHz", 6);
    rateBox.addItem ("192 kHz", 7);
    rateBox.onChange = [this]
    {
        const auto r = kRates[juce::jlimit (0, 6, rateBox.getSelectedId() - 1)];
        sendRequest ([r] (streamm::Header& h) { h.requestedRate.store (r); });
    };
    addAndMakeVisible (rateBox);

    bufferBox.addItem (FR ("Auto (30 ms)"), 1);
    bufferBox.addItem (FR ("15 ms (faible)"), 2);
    bufferBox.addItem ("30 ms", 3);
    bufferBox.addItem (FR ("60 ms (sûr)"), 4);
    bufferBox.addItem (FR ("120 ms (très sûr)"), 5);
    bufferBox.onChange = [this]
    {
        const int ms = kBuffers[juce::jlimit (0, 4, bufferBox.getSelectedId() - 1)];
        sendRequest ([ms] (streamm::Header& h) { h.requestedLatencyMs.store ((uint32_t) ms); });
    };
    addAndMakeVisible (bufferBox);

    sourceBox.setTooltip (FR ("Plusieurs instances de streamm ouvertes : choisir celle qui part vers le stream"));
    sourceBox.onChange = [this]
    {
        const int id = sourceBox.getSelectedId();
        const int slot = id <= 1 ? -1 : id - 2;
        sendRequest ([slot] (streamm::Header& h) { h.requestedSlot.store (slot); });
    };
    addAndMakeVisible (sourceBox);

    channelsBox.addItem (FR ("Stéréo"), 1);
    channelsBox.addItem (FR ("Toutes"), 2);
    channelsAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.params, "channels", channelsBox);
    advancedButton.setButtonText (FR ("Réglages avancés"));
    channelsBox.setTooltip (FR ("Stéréo : les 2 premières voies. Toutes : jusqu'à 8 voies (bus multicanal)"));
    addAndMakeVisible (channelsBox);

    advancedButton.setClickingTogglesState (true);
    advancedButton.onClick = [this] { advancedOpen = advancedButton.getToggleState(); layoutHeight(); };
    addAndMakeVisible (advancedButton);

    skin.registerControl (streamButton, "stream", "Streaming", "Stream");
    skin.registerControl (meter, "meter", FR ("VU-mètre"), "Signal");
    skin.registerControl (levelSlider, "level", "Niveau", "Signal");
    skin.registerControl (deviceBox, "device", FR ("Périphérique"), "Destinations");
    skin.registerControl (rateBox, "rate", FR ("Fréquence"), FR ("Réglages"));
    skin.registerControl (bufferBox, "buffer", "Buffer", FR ("Réglages"));
    skin.registerControl (sourceBox, "source", "Flux", FR ("Réglages"));
    skin.attach (*this);

    refreshEngineInfo();
    const auto ws = skin.windowSize (kW, kH);
    setSize (ws.getWidth(), ws.getHeight());
    startTimerHz (30);
}

StreammEditor::~StreammEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void StreammEditor::layoutHeight()
{
    setSize (getWidth(), kH + (advancedOpen ? kAdvH : 0));
}

void StreammEditor::sendRequest (std::function<void (streamm::Header&)> fn)
{
    if (auto* h = proc.getWriter().getHeader())
    {
        fn (*h);
        h->requestSeq.fetch_add (1, std::memory_order_acq_rel);
    }
}

void StreammEditor::paint (juce::Graphics& g)
{
    g.fillAll (pal.bg);
    // title bar
    g.setColour (pal.text);
    g.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    g.drawText ("streamm", 18, 8, 200, 28, juce::Justification::centredLeft);
    g.setColour (pal.dim);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (FR ("v" JucePlugin_VersionString "  ·  DAW → OBS / Discord"), 122, 8, 260, 30, juce::Justification::centredLeft);

    const auto st = proc.getEngineState();
    const juce::Colour dot = st == StreammProcessor::EngineState::connected ? pal.ok
                           : st == StreammProcessor::EngineState::starting ? pal.warn : pal.accent;
    g.setColour (dot);
    g.fillEllipse ((float) getWidth() - 30.0f, 18.0f, 9.0f, 9.0f);

    auto section = [&] (juce::Rectangle<int> r, const juce::String& title)
    {
        g.setColour (pal.panel);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (pal.edge);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 6.0f, 1.0f);
        g.setColour (pal.dim);
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        g.drawText (title, r.getX() + 12, r.getY() + 6, r.getWidth() - 24, 16, juce::Justification::centredLeft);
    };
    section (streamArea, "STREAM");
    section (signalArea, "SIGNAL");
    section (destArea, "DESTINATIONS");
    section (settingsArea, FR ("RÉGLAGES"));
    if (advancedOpen) section (advArea, FR ("AVANCÉ"));
}

void StreammEditor::resized()
{
    auto r = getLocalBounds().reduced (12).withTrimmedTop (34);
    auto main = r.removeFromTop (kH - 12 - 34 - 12);
    if (advancedOpen) { r.removeFromTop (8); advArea = r; } else advArea = {};

    streamArea = main.removeFromLeft (180);
    main.removeFromLeft (8);
    signalArea = main.removeFromLeft (150);
    main.removeFromLeft (8);
    destArea = main.removeFromTop (118);
    main.removeFromTop (8);
    settingsArea = main;

    {   auto a = streamArea.reduced (12).withTrimmedTop (18);
        streamButton.setBounds (a.removeFromTop (128).withSizeKeepingCentre (128, 128));
        a.removeFromTop (6);
        engineLabel.setBounds (a.removeFromTop (18));
        broadcastLabel.setBounds (a.removeFromTop (18));
        errorLabel.setBounds (a);
    }
    {   auto a = signalArea.reduced (12).withTrimmedTop (18);
        auto bottom = a.removeFromBottom (44);
        peakLabel.setBounds (a.removeFromBottom (16));
        meter.setBounds (a.reduced (6, 2));
        levelLabel.setBounds (bottom.removeFromTop (18));
        levelSlider.setBounds (bottom.removeFromTop (22));
    }
    {   auto a = destArea.reduced (12).withTrimmedTop (18);
        deviceBox.setBounds (a.removeFromTop (24));
        a.removeFromTop (6);
        destHint.setBounds (a);
    }
    {   auto a = settingsArea.reduced (12).withTrimmedTop (18);
        auto row = [&] (juce::Label& l, juce::Component& c)
        {
            auto line = a.removeFromTop (24);
            l.setBounds (line.removeFromLeft (104));
            c.setBounds (line);
            a.removeFromTop (5);
        };
        row (rateLabel, rateBox);
        row (bufferLabel, bufferBox);
        row (sourceLabel, sourceBox);
        auto last = a.removeFromTop (24);
        channelsLabel.setBounds (last.removeFromLeft (54));
        channelsBox.setBounds (last.removeFromLeft (juce::jmax (80, last.getWidth() - 136)));
        last.removeFromLeft (6);
        advancedButton.setBounds (last);
    }
    advancedText.setVisible (advancedOpen);
    if (advancedOpen) advancedText.setBounds (advArea.reduced (12).withTrimmedTop (16));

    skin.applyLayout();
}

void StreammEditor::refreshEngineInfo()
{
    auto* h = proc.getWriter().getHeader();
    char buf[128];

    // devices offered by the engine
    juce::StringArray devices;
    if (h != nullptr)
        for (uint32_t i = 0; i < juce::jmin ((uint32_t) streamm::kMaxDevices, h->numDevices.load()); ++i)
            if (h->devices[i].get (buf, sizeof (buf)) && buf[0] != 0) devices.add (juce::String::fromUTF8 (buf));
    juce::String requested;
    if (h != nullptr && h->requestedDevice.get (buf, sizeof (buf))) requested = juce::String::fromUTF8 (buf);
    if (devices != lastDevices || requested != lastDevice)
    {
        lastDevices = devices; lastDevice = requested;
        deviceBox.clear (juce::dontSendNotification);
        deviceBox.addItem (FR ("Automatique (périphérique virtuel)"), 1);
        for (int i = 0; i < devices.size(); ++i) deviceBox.addItem (devices[i], i + 2);
        const int idx = devices.indexOf (requested);
        deviceBox.setSelectedId (idx >= 0 ? idx + 2 : 1, juce::dontSendNotification);
    }

    // instances
    juce::StringArray sources;
    juce::Array<int> sourceSlots;
    if (h != nullptr)
        for (int i = 0; i < streamm::kMaxSlots; ++i)
            if (h->slots[i].state.load() == streamm::slotActive && h->slots[i].name.get (buf, sizeof (buf)))
            {
                auto name = juce::String::fromUTF8 (buf);
                if (i == proc.getWriter().slotIndex()) name += FR (" (cette instance)");
                sources.add (juce::String (i + 1) + " - " + name);
                sourceSlots.add (i);
            }
    const int reqSlot = h != nullptr ? h->requestedSlot.load() : -1;
    if (sources != lastSources || sourceBox.getSelectedId() != (reqSlot < 0 ? 1 : reqSlot + 2))
    {
        lastSources = sources;
        sourceBox.clear (juce::dontSendNotification);
        sourceBox.addItem (FR ("Automatique (dernière activée)"), 1);
        for (int i = 0; i < sources.size(); ++i) sourceBox.addItem (sources[i], sourceSlots[i] + 2);
        sourceBox.setSelectedId (reqSlot < 0 ? 1 : reqSlot + 2, juce::dontSendNotification);
    }

    if (h != nullptr)
    {
        const auto rate = h->requestedRate.load();
        int rid = 1;
        for (int i = 0; i < 7; ++i) if (kRates[i] == rate) rid = i + 1;
        rateBox.setSelectedId (rid, juce::dontSendNotification);
        const auto ms = (int) h->requestedLatencyMs.load();
        int bid = 1;
        for (int i = 0; i < 5; ++i) if (kBuffers[i] == ms) bid = i + 1;
        bufferBox.setSelectedId (bid, juce::dontSendNotification);
    }
}

void StreammEditor::timerCallback()
{
    ++frame;
    // meters
    for (int c = 0; c < 2; ++c)
    {
        auto& m = proc.meters[(size_t) c];
        meter.push (c, m.peak.exchange (0.0f), m.rms.exchange (0.0f), m.clipped.load());
    }
    const float hold = juce::jmax (meter.peakDb (0), meter.peakDb (1));
    peakLabel.setText (hold <= -99.0f ? FR ("crête -∞") : FR ("crête ") + juce::String (hold, 1) + " dB", juce::dontSendNotification);
    const float lvl = proc.params.getRawParameterValue ("level")->load();
    levelLabel.setText (FR ("Niveau du stream  ") + (lvl <= -59.9f ? FR ("-∞") : juce::String (lvl, 1) + " dB"), juce::dontSendNotification);

    const bool broadcasting = proc.isBroadcasting();
    streamButton.live = broadcasting;
    streamButton.pulse += 0.12f;
    if (streamButton.getToggleState()) streamButton.repaint();

    if (frame % 6 != 0) return;      // texts at 5 Hz

    auto* h = proc.getWriter().getHeader();
    char buf[128];
    juce::String deviceName, engineMsg;
    if (h != nullptr && h->engineDeviceName.get (buf, sizeof (buf))) deviceName = juce::String::fromUTF8 (buf);
    if (h != nullptr && h->engineMessage.get (buf, sizeof (buf))) engineMsg = juce::String::fromUTF8 (buf);
    const uint32_t status = h != nullptr ? h->engineStatus.load() : 0;

    switch (proc.getEngineState())
    {
        case StreammProcessor::EngineState::connected:
            engineLabel.setText (FR ("● Moteur connecté"), juce::dontSendNotification);
            engineLabel.setColour (juce::Label::textColourId, pal.ok); break;
        case StreammProcessor::EngineState::starting:
            engineLabel.setText (FR ("● Moteur : démarrage…"), juce::dontSendNotification);
            engineLabel.setColour (juce::Label::textColourId, pal.warn); break;
        case StreammProcessor::EngineState::notInstalled:
            engineLabel.setText (FR ("● Moteur non installé"), juce::dontSendNotification);
            engineLabel.setColour (juce::Label::textColourId, pal.accent); break;
        case StreammProcessor::EngineState::error:
            engineLabel.setText (FR ("● Erreur de connexion"), juce::dontSendNotification);
            engineLabel.setColour (juce::Label::textColourId, pal.accent); break;
    }
    const bool on = streamButton.getToggleState();
    broadcastLabel.setText (! on ? FR ("○ Diffusion coupée")
                            : broadcasting ? FR ("● Diffusion active")
                            : FR ("○ En attente du moteur"), juce::dontSendNotification);
    broadcastLabel.setColour (juce::Label::textColourId, broadcasting ? pal.accent : pal.dim);

    juce::String err = proc.getConnectionError();
    if (err.isEmpty() && (status & (streamm::engineDeviceMissing | streamm::engineError)) != 0) err = engineMsg;
    if (err.isEmpty() && on && ! broadcasting && h != nullptr && h->engineActiveSlot.load() >= 0
        && h->engineActiveSlot.load() != proc.getWriter().slotIndex())
        err = FR ("Une autre instance est diffusée (voir Flux diffusé)");
    errorLabel.setText (err, juce::dontSendNotification);
    errorLabel.setTooltip (err);

    if ((status & streamm::engineDeviceOpen) != 0 && deviceName.isNotEmpty())
        destHint.setText (FR ("Sortie : ") + deviceName + "\n"
                          + FR ("OBS : Sources > Capture audio d'entrée > ") + (deviceName.containsIgnoreCase ("CABLE") ? "CABLE Output" : deviceName) + "\n"
                          + FR ("Discord : Voix > Périphérique d'entrée > ") + (deviceName.containsIgnoreCase ("CABLE") ? "CABLE Output" : deviceName),
                          juce::dontSendNotification);
    else
        destHint.setText (FR ("OBS / Discord / autres applications : choisir le périphérique virtuel de streamm comme entrée audio."),
                          juce::dontSendNotification);

    refreshEngineInfo();

    if (advancedOpen && h != nullptr)
    {
        juce::String t;
        t << FR ("Instance n° ") << (proc.getWriter().slotIndex() + 1) << "   session " << juce::String (proc.getCurrentSampleRate() / 1000.0, 1)
          << " kHz, " << proc.getNumStreamChannels() << " voie(s)   " << FR ("crête envoyée ") << juce::String (toDb (proc.streamPeak.exchange (0.0f)), 1) << " dB\n";
        t << FR ("Périphérique ") << juce::String (h->engineDeviceRate.load() / 1000.0, 1) << " kHz, bloc " << (int) h->engineDeviceBlock.load()
          << FR ("   latence mesurée ") << juce::String (h->engineLatencyUs.load() / 1000.0, 1) << " ms (cible "
          << juce::String (h->engineTargetLatencyUs.load() / 1000.0, 1) << " ms)\n";
        t << FR ("Correction d'horloge ") << (int) h->engineDriftPpm.load() << " ppm   coupures " << (juce::int64) h->engineUnderruns.load()
          << "   resynchronisations " << (juce::int64) h->engineResyncs.load() << "\n";
        t << engineMsg;
        advancedText.setText (t, juce::dontSendNotification);
    }
    repaint (getWidth() - 40, 10, 30, 30);
}

juce::AudioProcessorEditor* StreammProcessor::createEditor() { return new StreammEditor (*this); }
