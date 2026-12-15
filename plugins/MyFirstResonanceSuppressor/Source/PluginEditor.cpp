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
        { ParamIDs::amount,      "AMOUNT",      "Amount",
          "How much of the measured excess is actually cut. 0 % is a true bypass." },
        { ParamIDs::depth,       "DEPTH",       "Depth",
          "Ceiling for one band's cut, so a strong resonance cannot hollow out the sound." },
        { ParamIDs::sensitivity, "SENSITIVITY", "Sensitivity",
          "How far a band must sit above the spectral average before it is touched." },
        { ParamIDs::speed,       "SPEED",       "Speed",
          "Release of the cut. Slow rides over a phrase, fast follows a moving resonance." },
    };
}

MyFirstResonanceSuppressorAudioProcessorEditor::MyFirstResonanceSuppressorAudioProcessorEditor (
        MyFirstResonanceSuppressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 300, 900, 560);

    titleLabel.setText ("MyFirstResonanceSuppressor", juce::dontSendNotification);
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

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (520, 300);
    startTimerHz (8);
}

MyFirstResonanceSuppressorAudioProcessorEditor::~MyFirstResonanceSuppressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstResonanceSuppressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstResonanceSuppressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = area.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstResonanceSuppressorAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    const auto rate = sampleRate > 0.0
                          ? juce::String (sampleRate / 1000.0, 1) + " kHz"
                          : juce::String ("not prepared");

    infoLabel.setText (rate + "  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  cut "
                           + juce::String (processorRef.getReductionDb(), 1) + " dB",
                       juce::dontSendNotification);
}
