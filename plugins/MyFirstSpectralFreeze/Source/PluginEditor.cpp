#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2431 };
    const juce::Colour backgroundBottom { 0xff0d1219 };
    const juce::Colour accent           { 0xff6aa9ff };
    const juce::Colour accentDim        { 0xff35547a };
    const juce::Colour textPrimary      { 0xffe8eef7 };
    const juce::Colour textSecondary    { 0xff8c9aac };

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

    void styleToggle (juce::ToggleButton& button)
    {
        button.setColour (juce::ToggleButton::textColourId, textPrimary);
        button.setColour (juce::ToggleButton::tickColourId, accent);
    }
}

MyFirstSpectralFreezeAudioProcessorEditor::MyFirstSpectralFreezeAudioProcessorEditor
    (MyFirstSpectralFreezeAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setSize (380, 240);

    titleLabel.setText ("MyFirstSpectralFreeze", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      11.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (infoLabel);

    const char* labels[] = { "BLUR", "MIX" };

    for (size_t i = 0; i < knobs.size(); ++i)
    {
        styleKnobLabel (knobs[i].label, labels[i]);
        styleRotary (knobs[i].slider);

        addAndMakeVisible (knobs[i].label);
        addAndMakeVisible (knobs[i].slider);
    }

    styleToggle (freezeButton);
    styleToggle (bypassButton);

    freezeButton.setTooltip ("Hold the current spectrum and sustain it");
    bypassButton.setTooltip ("Pass the delayed dry signal through");

    addAndMakeVisible (freezeButton);
    addAndMakeVisible (bypassButton);

    attachments[0] = std::make_unique<SliderAttachment> (apvts, ParamIDs::blur, knobs[0].slider);
    attachments[1] = std::make_unique<SliderAttachment> (apvts, ParamIDs::mix, knobs[1].slider);

    freezeAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::freeze, freezeButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    startTimerHz (20);
}

MyFirstSpectralFreezeAudioProcessorEditor::~MyFirstSpectralFreezeAudioProcessorEditor() = default;

//==============================================================================
void MyFirstSpectralFreezeAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillAll();

    g.setColour (accentDim);
    g.fillRect (0, 44, getWidth(), 1);

    // A thin bar that shows how much of the held spectrum is in the output.
    const auto barArea = juce::Rectangle<float> (16.0f, (float) getHeight() - 18.0f,
                                                 (float) getWidth() - 32.0f, 4.0f);
    g.setColour (textSecondary.withAlpha (0.2f));
    g.fillRoundedRectangle (barArea, 2.0f);
    g.setColour (accent);
    g.fillRoundedRectangle (barArea.withWidth (barArea.getWidth() * freezeDisplay), 2.0f);
}

void MyFirstSpectralFreezeAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (28);
    titleLabel.setBounds (header.removeFromLeft (220));
    infoLabel.setBounds (header);

    area.removeFromTop (10);

    auto buttons = area.removeFromBottom (28);
    freezeButton.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (12);
    bypassButton.setBounds (buttons.removeFromLeft (110));

    area.removeFromBottom (12);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (auto& knob : knobs)
    {
        auto column = area.removeFromLeft (knobWidth).reduced (4);
        knob.label.setBounds (column.removeFromTop (16));
        knob.slider.setBounds (column);
    }
}

void MyFirstSpectralFreezeAudioProcessorEditor::timerCallback()
{
    freezeDisplay = processorRef.getFreezeAmount();

    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto blockSize = processorRef.getCurrentBlockSize();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz / " + juce::String (blockSize)
                           : juce::String ("--"),
                       juce::dontSendNotification);

    repaint();
}
