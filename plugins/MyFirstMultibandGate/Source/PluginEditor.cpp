#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xff6fb3d2 };
    const juce::Colour accentDim        { 0xff3d5a6a };
    const juce::Colour textPrimary      { 0xfff0f4f7 };
    const juce::Colour textSecondary    { 0xff98a4ad };

    void styleLabel (juce::Label& label, const juce::String& text)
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
        { ParamIDs::lowSplit,  "LOW SPLIT",  "Low split",
          "Low band ends here. Everything below it is gated on its own." },
        { ParamIDs::highSplit, "HIGH SPLIT", "High split",
          "High band starts here. The mid band sits between the two splits." },
        { ParamIDs::threshold, "THRESHOLD",  "Threshold",
          "A band opens when its level is above this. 3 dB of hysteresis stops it chattering." },
        { ParamIDs::range,     "RANGE",      "Range",
          "How far a closed band is turned down. 0 dB switches the gate off." },
        { ParamIDs::attack,    "ATTACK",     "Attack",
          "How fast a band opens once it is above the threshold." },
        { ParamIDs::release,   "RELEASE",    "Release",
          "How fast a band closes again. The detector falls with the same time." },
    };
}

MyFirstMultibandGateAudioProcessorEditor::MyFirstMultibandGateAudioProcessorEditor (
        MyFirstMultibandGateAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 380, 960, 640);

    titleLabel.setText ("MyFirstMultibandGate", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        sliderAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                       knob.slider);
    }

    styleLabel (listenLabel, "LISTEN");
    listenBox.setComponentID ("listenBox");
    listenBox.setTitle ("Listen");
    listenBox.setDescription ("Solo one band to hear what its gate is doing.");
    listenBox.setTooltip (listenBox.getDescription());
    listenBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    listenBox.setColour (juce::ComboBox::textColourId, textPrimary);
    listenBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    listenBox.setColour (juce::ComboBox::arrowColourId, accent);

    addAndMakeVisible (listenLabel);
    addAndMakeVisible (listenBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::listen)))
        listenBox.addItemList (parameter->getAllValueStrings(), 1);

    listenAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::listen, listenBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 380);
    startTimerHz (10);
}

MyFirstMultibandGateAudioProcessorEditor::~MyFirstMultibandGateAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandGateAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandGateAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);

    listenLabel.setBounds (footer.removeFromLeft (60));
    listenBox.setBounds (footer.removeFromLeft (120).withSizeKeepingCentre (120, 26));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto knobWidth = area.getWidth() / 3;

    for (int row = 0; row < 2; ++row)
    {
        auto knobRow = area.removeFromTop (area.getHeight() / (2 - row));

        for (int column = 0; column < 3; ++column)
        {
            const auto index = (size_t) (row * 3 + column);
            auto cell = knobRow.removeFromLeft (knobWidth).reduced (8);

            knobs[index].label.setBounds (cell.removeFromTop (16));
            knobs[index].slider.setBounds (cell);
        }
    }
}

//==============================================================================
void MyFirstMultibandGateAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  GR "
                                 + juce::String (processorRef.getGainReductionDb(), 1) + " dB"
                           : "not prepared",
                       juce::dontSendNotification);
}
