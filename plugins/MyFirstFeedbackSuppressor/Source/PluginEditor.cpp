#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff211d24 };
    const juce::Colour backgroundBottom { 0xff100e13 };
    const juce::Colour accent           { 0xffd98a6a };
    const juce::Colour accentDim        { 0xff6a4a3d };
    const juce::Colour textPrimary      { 0xfff4efec };
    const juce::Colour textSecondary    { 0xffa89a94 };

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
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::sensitivity, "SENSITIVITY",
          "How far a peak must stand out of the local spectrum before it counts as feedback." },
        { ParamIDs::depth, "DEPTH",
          "How much of the howl each notch removes. 0 % leaves the signal untouched." },
        { ParamIDs::width, "WIDTH",
          "Notch Q. Narrow notches remove less of the music around the howl." },
        { ParamIDs::hold, "HOLD",
          "How long a notch stays after the howl stops before it fades out." },
    };

    struct ChoiceSpec
    {
        const char* parameterID;
        const char* label;
        const char* description;
    };

    constexpr ChoiceSpec choiceSpecs[] = {
        { ParamIDs::notches, "MAX NOTCHES",
          "Upper limit on simultaneous notches. More notches catch more howls." },
    };
}

MyFirstFeedbackSuppressorAudioProcessorEditor::MyFirstFeedbackSuppressorAudioProcessorEditor (
        MyFirstFeedbackSuppressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 320, 1000, 620);

    titleLabel.setText ("MyFirstFeedbackSuppressor", juce::dontSendNotification);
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
        knob.slider.setTitle (spec.label);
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

    for (size_t index = 0; index < choices.size(); ++index)
    {
        auto& choice = choices[index];
        const auto& spec = choiceSpecs[index];

        styleLabel (choice.label, spec.label);

        choice.box.setComponentID (juce::String (spec.parameterID) + "Box");
        choice.box.setTitle (spec.label);
        choice.box.setDescription (spec.description);
        choice.box.setTooltip (spec.description);
        choice.box.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
        choice.box.setColour (juce::ComboBox::textColourId, textPrimary);
        choice.box.setColour (juce::ComboBox::outlineColourId, accentDim);
        choice.box.setColour (juce::ComboBox::arrowColourId, accent);

        addAndMakeVisible (choice.label);
        addAndMakeVisible (choice.box);

        if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
                apvts.getParameter (spec.parameterID)))
            choice.box.addItemList (parameter->getAllValueStrings(), 1);

        comboAttachments[index] = std::make_unique<ComboBoxAttachment> (apvts, spec.parameterID,
                                                                        choice.box);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 320);
    startTimerHz (8);
}

MyFirstFeedbackSuppressorAudioProcessorEditor::~MyFirstFeedbackSuppressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstFeedbackSuppressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstFeedbackSuppressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto choiceRow = area.removeFromBottom (52);
    const auto choiceWidth = choiceRow.getWidth() / (int) choices.size();

    for (size_t index = 0; index < choices.size(); ++index)
    {
        auto cell = choiceRow.removeFromLeft (choiceWidth).reduced (8, 0);
        choices[index].label.setBounds (cell.removeFromTop (16));
        choices[index].box.setBounds (cell.removeFromTop (28));
    }

    area.removeFromBottom (8);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = area.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstFeedbackSuppressorAudioProcessorEditor::timerCallback()
{
    const auto count = processorRef.getActiveNotchCount();
    const auto detected = processorRef.getDetectedFrequency();

    juce::String status;

    if (count > 0)
        status << count << (count == 1 ? " notch" : " notches");
    else
        status << "listening";

    if (detected > 0.0f)
        status << "  |  " << juce::String (detected, detected < 1000.0f ? 1 : 0) << " Hz";

    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? status + "  |  " + juce::String (sampleRate / 1000.0, 1) + " kHz"
                           : "not prepared",
                       juce::dontSendNotification);
}
