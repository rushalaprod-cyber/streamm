#pragma once

#include "PluginProcessor.h"
#include <eco_skin/eco_skin.h>

namespace streamm_ui
{
struct Palette
{
    juce::Colour bg { 0xff000000 }, panel { 0xff0b0b0d }, edge { 0xff232328 }, track { 0xff1c1c22 };
    juce::Colour text { 0xffecebef }, dim { 0xff8a8a94 }, accent { 0xffff2d55 }, ok { 0xff86f25a }, warn { 0xffd6b26c };
};

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    explicit LookAndFeel (Palette&);
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int, int, int, int, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return juce::Font (juce::FontOptions (13.0f)); }
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float, float,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    Palette& pal;
};

/** Big round ON / OFF button. */
class StreamButton : public juce::ToggleButton
{
public:
    explicit StreamButton (Palette& p) : pal (p) { setClickingTogglesState (true); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
    float pulse = 0.0f;
    bool live = false;     // the engine is really playing this instance
private:
    Palette& pal;
};

/** Stereo peak / RMS meter with peak hold and clip LEDs. */
class StereoMeter : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit StereoMeter (Palette& p) : pal (p) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { if (onReset) onReset(); }
    void push (int ch, float peak, float rms, bool clip);
    std::function<void()> onReset;
    float peakDb (int ch) const { return holdDb[ch]; }
private:
    Palette& pal;
    float peakDisp[2] { -100, -100 }, rmsDisp[2] { -100, -100 }, holdDb[2] { -100, -100 };
    int holdFrames[2] {};
    bool clip[2] {};
};
} // namespace streamm_ui

class StreammEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit StreammEditor (StreammProcessor&);
    ~StreammEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshEngineInfo();
    void sendRequest (std::function<void (streamm::Header&)>);
    void layoutHeight();

    StreammProcessor& proc;
    streamm_ui::Palette pal;
    streamm_ui::LookAndFeel lnf { pal };
    juce::TooltipWindow tooltips { this, 700 };
    eco::Skin skin { "streamm", "streamm", JucePlugin_VersionString };

    streamm_ui::StreamButton streamButton { pal };
    juce::AudioProcessorValueTreeState::ButtonAttachment streamAttach;
    juce::Label engineLabel, broadcastLabel, errorLabel;

    streamm_ui::StereoMeter meter { pal };
    juce::Label peakLabel;
    juce::Slider levelSlider;
    juce::AudioProcessorValueTreeState::SliderAttachment levelAttach;
    juce::Label levelLabel;

    juce::ComboBox deviceBox;
    juce::Label destHint;

    juce::ComboBox rateBox, bufferBox, sourceBox, channelsBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> channelsAttach;
    juce::Label rateLabel, bufferLabel, sourceLabel, channelsLabel;
    juce::TextButton advancedButton;
    juce::Label advancedText;
    bool advancedOpen = false;

    juce::StringArray lastDevices, lastSources;
    juce::String lastDevice;
    int frame = 0;
    juce::Rectangle<int> streamArea, signalArea, destArea, settingsArea, advArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StreammEditor)
};
