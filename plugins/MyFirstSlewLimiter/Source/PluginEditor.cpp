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
        { ParamIDs::rate, "SLEW RATE", "Slew Rate",
          "Highest frequency whose steepest slope still passes unclipped. Lower values soften more." },
        { ParamIDs::mix,  "MIX",       "Mix",
          "Balance between the untouched input and the slew-limited signal." },
    };
}

MyFirstSlewLimiterAudioProcessorEditor::MyFirstSlewLimiterAudioProcessorEditor (
        MyFirstSlewLimiterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (420, 280, 820, 520);

    titleLabel.setText ("MyFirstSlewLimiter", juce::dontSendNotification);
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

    styleLabel (shapeLabel, "SHAPE");
    shapeBox.setComponentID ("shapeBox");
    shapeBox.setTitle ("Shape");
    shapeBox.setDescription ("Hard clamps the edge; Soft rounds it with less harsh distortion.");
    shapeBox.setTooltip (shapeBox.getDescription());
    shapeBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    shapeBox.setColour (juce::ComboBox::textColourId, textPrimary);
    shapeBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    shapeBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (shapeLabel);
    addAndMakeVisible (shapeBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::shape)))
        shapeBox.addItemList (parameter->getAllValueStrings(), 1);

    comboAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::shape, shapeBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (420, 280);
    startTimerHz (4);
}

MyFirstSlewLimiterAudioProcessorEditor::~MyFirstSlewLimiterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSlewLimiterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstSlewLimiterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto knobRow = area.removeFromTop (juce::jmax (0, area.getHeight() - 52));

    const auto knobWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = knobRow.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    area.removeFromTop (8);

    auto shapeCell = area.removeFromLeft (area.getWidth() / 2).reduced (8, 0);
    shapeLabel.setBounds (shapeCell.removeFromTop (16));
    shapeBox.setBounds (shapeCell.removeFromTop (28));
}

//==============================================================================
void MyFirstSlewLimiterAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  max step "
                                 + juce::String (processorRef.getCurrentMaxStep(), 4)
                                 + " per sample"
                           : "not prepared",
                       juce::dontSendNotification);
}
