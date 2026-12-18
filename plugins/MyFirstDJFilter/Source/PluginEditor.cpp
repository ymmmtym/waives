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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 88, 18);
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
        { ParamIDs::sweep,     "SWEEP",     "Sweep",
          "Centre is flat. Turn left to close a low-pass, right to open a high-pass." },
        { ParamIDs::resonance, "RESONANCE", "Resonance",
          "Emphasis at the moving corner. High values ring, so watch the output trim." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "Parallel blend between the dry signal and the filter." },
        { ParamIDs::output,    "OUTPUT",    "Output",
          "Trim after the filter, to compensate for a resonant boost." },
    };
}

MyFirstDJFilterAudioProcessorEditor::MyFirstDJFilterAudioProcessorEditor (
        MyFirstDJFilterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 320, 1000, 600);

    titleLabel.setText ("MyFirstDJFilter", juce::dontSendNotification);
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

    styleLabel (slopeLabel, "SLOPE");
    slopeBox.setComponentID ("slopeBox");
    slopeBox.setTitle ("Slope");
    slopeBox.setTooltip ("Steepness of the filter. 24 dB/oct cuts more of the band that is left behind.");
    slopeBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    slopeBox.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.4f));
    slopeBox.setColour (juce::ComboBox::textColourId, textPrimary);
    slopeBox.setColour (juce::ComboBox::arrowColourId, textSecondary);
    addAndMakeVisible (slopeLabel);
    addAndMakeVisible (slopeBox);
    comboAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::slope, slopeBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textSecondary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (640, 360);
}

MyFirstDJFilterAudioProcessorEditor::~MyFirstDJFilterAudioProcessorEditor() = default;

//==============================================================================
void MyFirstDJFilterAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillAll();

    g.setColour (accent.withAlpha (0.25f));
    g.fillRect (0, 0, getWidth(), 2);
}

void MyFirstDJFilterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (58);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (34);
    bypassButton.setBounds (footer.removeFromLeft (120));

    auto slopeRow = area.removeFromBottom (62);
    slopeLabel.setBounds (slopeRow.removeFromTop (18));
    slopeBox.setBounds (slopeRow.removeFromLeft (160).reduced (0, 6));

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (auto& knob : knobs)
    {
        auto column = area.removeFromLeft (knobWidth).reduced (6);
        knob.label.setBounds (column.removeFromTop (18));
        knob.slider.setBounds (column);
    }
}
