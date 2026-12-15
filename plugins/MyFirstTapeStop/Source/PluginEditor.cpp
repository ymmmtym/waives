#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241a1a };
    const juce::Colour backgroundBottom { 0xff120b0b };
    const juce::Colour accent           { 0xffe8a05f };
    const juce::Colour accentDim        { 0xff7a4a2f };
    const juce::Colour textPrimary      { 0xfff7efe9 };
    const juce::Colour textSecondary    { 0xffae9a8f };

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
        { ParamIDs::time,   "TIME",   "Time",   "How long the tape takes to stop or spin back up." },
        { ParamIDs::curve,  "CURVE",  "Curve",  "Shape of the speed ramp. Low values drop the pitch late." },
        { ParamIDs::output, "OUTPUT", "Output", "Output gain after the effect." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");
}

MyFirstTapeStopAudioProcessorEditor::MyFirstTapeStopAudioProcessorEditor (MyFirstTapeStopAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 320, 900, 620);

    titleLabel.setText ("MyFirstTapeStop", juce::dontSendNotification);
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

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);
    }

    stopButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    stopButton.setColour (juce::ToggleButton::tickColourId, accent);
    stopButton.setTitle ("Stop");
    stopButton.setTooltip ("Slow the tape to a halt. Release to spin it back up.");
    addAndMakeVisible (stopButton);
    stopAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::stop, stopButton);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (2);

    setSize (520, 340);
}

MyFirstTapeStopAudioProcessorEditor::~MyFirstTapeStopAudioProcessorEditor()
{
    stopTimer();
}

void MyFirstTapeStopAudioProcessorEditor::timerCallback()
{
    refreshStatus();
}

void MyFirstTapeStopAudioProcessorEditor::refreshStatus()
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
void MyFirstTapeStopAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 70, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstTapeStopAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (54);
    stopButton.setBounds (footer.removeFromLeft (120).withSizeKeepingCentre (110, 28));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}
