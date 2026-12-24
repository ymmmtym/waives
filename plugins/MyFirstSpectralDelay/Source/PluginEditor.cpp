#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundColour { 0xff14161c };
    const juce::Colour panelColour      { 0xff1e2230 };
    const juce::Colour accentColour     { 0xff5ac8fa };
    const juce::Colour textColour       { 0xffe6e8ee };
    const juce::Colour dimTextColour    { 0xff8b93a7 };

    constexpr int knobWidth = 92;
    constexpr int knobHeight = 78;
    constexpr int textBoxHeight = 16;

    const char* const parameterIDs[numKnobs] = { ParamIDs::delay, ParamIDs::spread,
                                                 ParamIDs::feedback, ParamIDs::tone,
                                                 ParamIDs::mix };
    const char* const knobNames[numKnobs] = { "Delay", "Spread", "Feedback", "Tone", "Mix" };
}

//==============================================================================
MyFirstSpectralDelayAudioProcessorEditor::MyFirstSpectralDelayAudioProcessorEditor (
    MyFirstSpectralDelayAudioProcessor& processor)
    : juce::AudioProcessorEditor (&processor),
      apvts (processor.getValueTreeState())
{
    setSize (520, 210);

    for (int i = 0; i < numKnobs; ++i)
    {
        auto& knob = knobs[(size_t) i];

        knob.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        knob.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, knobWidth - 20, textBoxHeight);
        knob.slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                         juce::MathConstants<float>::pi * 2.8f, true);
        knob.slider.setColour (juce::Slider::rotarySliderFillColourId, accentColour);
        knob.slider.setColour (juce::Slider::rotarySliderOutlineColourId, panelColour);
        knob.slider.setColour (juce::Slider::thumbColourId, textColour);
        knob.slider.setColour (juce::Slider::textBoxTextColourId, textColour);
        knob.slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (knob.slider);

        knob.label.setText (knobNames[i], juce::dontSendNotification);
        knob.label.setJustificationType (juce::Justification::centred);
        knob.label.setColour (juce::Label::textColourId, dimTextColour);
        knob.label.attachToComponent (&knob.slider, false);
        addAndMakeVisible (knob.label);

        attachments[(size_t) i] = std::make_unique<SliderAttachment> (apvts, parameterIDs[i],
                                                                     knob.slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textColour);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accentColour);
    addAndMakeVisible (bypassButton);

    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);
}

MyFirstSpectralDelayAudioProcessorEditor::~MyFirstSpectralDelayAudioProcessorEditor() = default;

//==============================================================================
void MyFirstSpectralDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);

    g.setColour (panelColour);
    g.fillRoundedRectangle (getLocalBounds().reduced (10).toFloat(), 8.0f);

    g.setColour (textColour);
    g.setFont (juce::Font (juce::FontOptions (20.0f).withStyle ("Bold")));
    g.drawText ("Spectral Delay", 20, 16, getWidth() - 40, 24, juce::Justification::centredLeft);

    g.setColour (dimTextColour);
    g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("per-bin delay times  |  feedback cloud",
                20, 38, getWidth() - 40, 16, juce::Justification::centredLeft);
}

void MyFirstSpectralDelayAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (20);
    area.removeFromTop (46);

    auto row = area.removeFromTop (knobHeight + textBoxHeight);

    for (int i = 0; i < numKnobs; ++i)
    {
        auto cell = row.removeFromLeft (juce::jmax (knobWidth, row.getWidth() / (numKnobs - i)));
        knobs[(size_t) i].slider.setBounds (cell.withSizeKeepingCentre (knobWidth,
                                                                       knobHeight + textBoxHeight));
    }

    bypassButton.setBounds (getWidth() - 104, getHeight() - 36, 84, 22);
}
