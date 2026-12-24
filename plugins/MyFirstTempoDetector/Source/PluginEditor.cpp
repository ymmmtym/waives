#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const auto backgroundColour = juce::Colour (0xff12161c);
    const auto panelColour      = juce::Colour (0xff1b2230);
    const auto textColour       = juce::Colour (0xffe8edf5);
    const auto dimTextColour    = juce::Colour (0xff8b97a8);
    const auto accentColour     = juce::Colour (0xff49d3a0);

    void styleCaption (juce::Label& label, const juce::String& text, float size)
    {
        label.setText (text, juce::dontSendNotification);
        label.setJustificationType (juce::Justification::centredLeft);
        label.setColour (juce::Label::textColourId, dimTextColour);
        label.setFont (juce::FontOptions (size));
    }
}

//==============================================================================
MyFirstTempoDetectorAudioProcessorEditor::MyFirstTempoDetectorAudioProcessorEditor (
    MyFirstTempoDetectorAudioProcessor& processor)
    : AudioProcessorEditor (&processor),
      processorRef (processor),
      apvts (processor.getValueTreeState())
{
    titleLabel.setText ("TEMPO DETECTOR", juce::dontSendNotification);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    titleLabel.setColour (juce::Label::textColourId, textColour);
    titleLabel.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    addAndMakeVisible (titleLabel);

    styleCaption (bpmCaption, "DETECTED", 12.0f);
    styleCaption (confidenceCaption, "CONFIDENCE", 12.0f);
    styleCaption (minBpmCaption, "MIN BPM", 12.0f);
    styleCaption (maxBpmCaption, "MAX BPM", 12.0f);
    styleCaption (sensitivityCaption, "SENSITIVITY", 12.0f);

    for (auto* label : { &bpmCaption, &confidenceCaption, &minBpmCaption, &maxBpmCaption, &sensitivityCaption })
        addAndMakeVisible (*label);

    for (auto* slider : { &minBpmSlider, &maxBpmSlider, &sensitivitySlider })
    {
        slider->setSliderStyle (juce::Slider::LinearHorizontal);
        slider->setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 20);
        slider->setColour (juce::Slider::trackColourId, accentColour);
        slider->setColour (juce::Slider::textBoxTextColourId, textColour);
        slider->setColour (juce::Slider::textBoxBackgroundColourId, panelColour);
        slider->setColour (juce::Slider::textBoxOutlineColourId, panelColour);
        addAndMakeVisible (*slider);
    }

    resetButton.setColour (juce::TextButton::buttonColourId, panelColour);
    resetButton.setColour (juce::TextButton::textColourOffId, textColour);
    resetButton.onClick = [this] { processorRef.requestReset(); };
    addAndMakeVisible (resetButton);

    minBpmAttachment      = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                                apvts, ParamIDs::minBpm, minBpmSlider);
    maxBpmAttachment      = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                                apvts, ParamIDs::maxBpm, maxBpmSlider);
    sensitivityAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                                apvts, ParamIDs::sensitivity, sensitivitySlider);

    setSize (420, 300);
    startTimerHz (20);
}

MyFirstTempoDetectorAudioProcessorEditor::~MyFirstTempoDetectorAudioProcessorEditor() = default;

//==============================================================================
void MyFirstTempoDetectorAudioProcessorEditor::timerCallback()
{
    const auto bpm = processorRef.getDetectedBpm();
    const auto confidence = processorRef.getConfidence();

    if (! juce::approximatelyEqual (bpm, bpmDisplay)
        || ! juce::approximatelyEqual (confidence, confidenceDisplay))
    {
        bpmDisplay = bpm;
        confidenceDisplay = confidence;
        repaint();
    }
}

void MyFirstTempoDetectorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);

    g.setColour (panelColour);
    g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (8.0f).withTrimmedTop (40.0f), 8.0f);

    // BPM readout: the large number, or a dash until the detector has settled.
    g.setColour (bpmDisplay > 0.5f ? accentColour : dimTextColour);
    g.setFont (juce::FontOptions (46.0f, juce::Font::bold));

    const juce::Rectangle<int> readoutArea (16, 56, getWidth() - 32, 56);
    g.drawFittedText (bpmDisplay > 0.5f ? juce::String (juce::roundToInt (bpmDisplay))
                                        : juce::String ("--"),
                      readoutArea, juce::Justification::centredLeft, 1);

    g.setColour (dimTextColour);
    g.setFont (juce::FontOptions (14.0f));
    g.drawFittedText ("BPM", readoutArea.withTrimmedLeft (readoutArea.getWidth() - 60),
                      juce::Justification::centredRight, 1);

    // Confidence bar.
    const juce::Rectangle<float> bar (16.0f, 148.0f, (float) getWidth() - 32.0f, 8.0f);
    g.setColour (panelColour.brighter (0.15f));
    g.fillRoundedRectangle (bar, 4.0f);
    g.setColour (accentColour);
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, confidenceDisplay)), 4.0f);
}

void MyFirstTempoDetectorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    titleLabel.setBounds (area.removeFromTop (32));
    bpmCaption.setBounds (area.removeFromTop (16).withTrimmedTop (4));

    auto readout = area.removeFromTop (56);
    juce::ignoreUnused (readout);

    confidenceCaption.setBounds (area.removeFromTop (16).withTrimmedTop (4));
    area.removeFromTop (12);   // the confidence bar is painted, not laid out

    auto row = area.removeFromTop (26);
    minBpmCaption.setBounds (row.removeFromLeft (96));
    minBpmSlider.setBounds (row);

    row = area.removeFromTop (26);
    maxBpmCaption.setBounds (row.removeFromLeft (96));
    maxBpmSlider.setBounds (row);

    row = area.removeFromTop (26);
    sensitivityCaption.setBounds (row.removeFromLeft (96));
    sensitivitySlider.setBounds (row);

    resetButton.setBounds (area.removeFromBottom (28).removeFromRight (110));
}
