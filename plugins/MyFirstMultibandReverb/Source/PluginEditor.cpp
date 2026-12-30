#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2733 };
    const juce::Colour backgroundBottom { 0xff0a1016 };
    const juce::Colour accent           { 0xffe0b25f };
    const juce::Colour accentDim        { 0xff6b552f };
    const juce::Colour textPrimary      { 0xfff4efe4 };
    const juce::Colour textSecondary    { 0xff9aa6ad };

    void styleKnobLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }

    void styleRotary (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 82, 18);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                    juce::MathConstants<float>::pi * 2.8f,
                                    true);
        slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::lowSend,       "LOW",      "Low Send",       "Reverb send for the band below the low crossover." },
        { ParamIDs::midSend,       "MID",      "Mid Send",       "Reverb send for the band between the crossovers." },
        { ParamIDs::highSend,      "HIGH",     "High Send",      "Reverb send for the band above the high crossover." },
        { ParamIDs::lowCrossover,  "LOW XOVER", "Low Crossover", "Bottom of the mid band." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High Crossover", "Bottom of the high band." },
        { ParamIDs::size,          "SIZE",     "Size",           "Decay length of the reverb." },
        { ParamIDs::damping,       "DAMPING",  "Damping",        "High-frequency absorption in the tail." },
        { ParamIDs::width,         "WIDTH",    "Width",          "Stereo width of the reverb return." },
        { ParamIDs::mix,           "MIX",      "Mix",            "Blend between dry input and reverb." },
        { ParamIDs::output,        "OUTPUT",   "Output",         "Gain on the reverb return only." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 10,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMultibandReverbAudioProcessorEditor::MyFirstMultibandReverbAudioProcessorEditor (
    MyFirstMultibandReverbAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 400, 1200, 760);

    titleLabel.setText ("MyFirstMultibandReverb", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);
        knob.slider.setWantsKeyboardFocus (true);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (2);

    setSize (680, 400);
}

MyFirstMultibandReverbAudioProcessorEditor::~MyFirstMultibandReverbAudioProcessorEditor()
{
    stopTimer();
}

void MyFirstMultibandReverbAudioProcessorEditor::timerCallback()
{
    refreshStatus();
}

void MyFirstMultibandReverbAudioProcessorEditor::refreshStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto status = sampleRate > 0.0
                            ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                  + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                            : juce::String ("not prepared");

    if (statusLabel.getText() != status)
        statusLabel.setText (status, juce::dontSendNotification);
}

//==============================================================================
void MyFirstMultibandReverbAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 70, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandReverbAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (54);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    constexpr int columns = 5;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}
