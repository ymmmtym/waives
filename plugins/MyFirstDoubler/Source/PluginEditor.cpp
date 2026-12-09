#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2b33 };
    const juce::Colour backgroundBottom { 0xff0b1116 };
    const juce::Colour accent           { 0xff54c8d8 };
    const juce::Colour accentDim        { 0xff2d6c76 };
    const juce::Colour textPrimary      { 0xffeaf5f7 };
    const juce::Colour textSecondary    { 0xff8ba3a9 };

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
        { ParamIDs::mix,    "MIX",    "Mix",    "Blend between the dry take and the double." },
        { ParamIDs::time,   "TIME",   "Time",   "Delay of the double behind the dry take." },
        { ParamIDs::spread, "SPREAD", "Spread", "Extra delay on the right tap, for stereo width." },
        { ParamIDs::drift,  "DRIFT",  "Drift",  "Slow pitch movement, like a second performance." },
        { ParamIDs::rate,   "RATE",   "Rate",   "Speed of the drift modulation." },
        { ParamIDs::tone,   "TONE",   "Tone",   "Low-pass on the double, to sit it behind the dry." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");
}

MyFirstDoublerAudioProcessorEditor::MyFirstDoublerAudioProcessorEditor (
        MyFirstDoublerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1200, 800);

    titleLabel.setText ("MyFirstDoubler", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("Automatic double tracking", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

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

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (720, 420);
}

MyFirstDoublerAudioProcessorEditor::~MyFirstDoublerAudioProcessorEditor() = default;

//==============================================================================
void MyFirstDoublerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 62, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstDoublerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    auto footer = area.removeFromBottom (42);
    bypassButton.setBounds (footer.removeFromLeft (120).withSizeKeepingCentre (120, 26));

    area.reduce (4, 6);

    for (int row = 0; row < 2; ++row)
    {
        auto rowArea = area.removeFromTop (area.getHeight() / (2 - row));

        for (int column = 0; column < 3; ++column)
        {
            auto cell = rowArea.removeFromLeft (rowArea.getWidth() / (3 - column)).reduced (8);
            auto& knob = knobs[(size_t) (row * 3 + column)];

            knob.label.setBounds (cell.removeFromTop (18));
            knob.slider.setBounds (cell);
        }
    }
}
