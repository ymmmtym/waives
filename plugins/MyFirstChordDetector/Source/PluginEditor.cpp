#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff2a2230 };
    const juce::Colour backgroundBottom { 0xff120d16 };
    const juce::Colour accent           { 0xffb78fd6 };
    const juce::Colour accentDim        { 0xff6b557f };
    const juce::Colour textPrimary      { 0xfff1eaf6 };
    const juce::Colour textSecondary    { 0xff9c92a5 };
}

MyFirstChordDetectorAudioProcessorEditor::MyFirstChordDetectorAudioProcessorEditor (
        MyFirstChordDetectorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (false, false);

    titleLabel.setText ("MyFirstChordDetector", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("Live chord recognition", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    chordLabel.setText ("-", juce::dontSendNotification);
    chordLabel.setFont (juce::Font (juce::FontOptions (64.0f, juce::Font::bold)));
    chordLabel.setColour (juce::Label::textColourId, accent);
    chordLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (chordLabel);

    detailLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                        12.0f, juce::Font::plain)));
    detailLabel.setColour (juce::Label::textColourId, textSecondary);
    detailLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (detailLabel);

    sensitivityLabel.setText ("SENSITIVITY", juce::dontSendNotification);
    sensitivityLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    sensitivityLabel.setColour (juce::Label::textColourId, textSecondary);
    sensitivityLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (sensitivityLabel);

    sensitivitySlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    sensitivitySlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 82, 18);
    sensitivitySlider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                           juce::MathConstants<float>::pi * 2.8f,
                                           true);
    sensitivitySlider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    sensitivitySlider.setColour (juce::Slider::rotarySliderOutlineColourId,
                                 textSecondary.withAlpha (0.3f));
    sensitivitySlider.setColour (juce::Slider::thumbColourId, textPrimary);
    sensitivitySlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    sensitivitySlider.setColour (juce::Slider::textBoxBackgroundColourId,
                                 juce::Colours::transparentBlack);
    sensitivitySlider.setColour (juce::Slider::textBoxOutlineColourId,
                                 juce::Colours::transparentBlack);
    sensitivitySlider.setTitle ("Sensitivity");
    sensitivitySlider.setDescription ("How much of the spectrum must fit the chord template "
                                      "before a chord is shown.");
    sensitivitySlider.setTooltip (sensitivitySlider.getDescription());
    addAndMakeVisible (sensitivitySlider);

    bypassButton.setColour (juce::ToggleButton::textColourId, textSecondary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);

    sensitivityAttachment = std::make_unique<SliderAttachment> (
        apvts, ParamIDs::sensitivity, sensitivitySlider);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateReadout();
    startTimerHz (10);

    setSize (520, 340);
}

MyFirstChordDetectorAudioProcessorEditor::~MyFirstChordDetectorAudioProcessorEditor() = default;

//==============================================================================
void MyFirstChordDetectorAudioProcessorEditor::timerCallback()
{
    if (processorRef.pullAnalysis())
        updateReadout();
}

void MyFirstChordDetectorAudioProcessorEditor::updateReadout()
{
    const auto chord = processorRef.getChord();

    chordLabel.setText (waives::chord::chordName (chord), juce::dontSendNotification);

    detailLabel.setText (chord.root < 0
                             ? juce::String ("no chord above the sensitivity")
                             : (chord.minor ? "minor triad" : "major triad")
                                   + juce::String ("  -  ")
                                   + juce::String (juce::roundToInt (chord.score * 100.0f))
                                   + " % of the spectrum",
                         juce::dontSendNotification);

    repaint();
}

//==============================================================================
void MyFirstChordDetectorAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillRect (getLocalBounds());

    const auto& chroma = processorRef.getChroma();

    float peak = 0.0f;

    for (auto value : chroma)
        peak = juce::jmax (peak, value);

    auto bars = getLocalBounds().reduced (18).removeFromBottom (58);
    const auto barWidth = (float) bars.getWidth() / 12.0f;

    for (int index = 0; index < 12; ++index)
    {
        const auto normalised = peak > 1.0e-9f ? chroma[(size_t) index] / peak : 0.0f;
        const auto height = juce::jmax (2.0f, (float) bars.getHeight() * normalised);

        const juce::Rectangle<float> bar ((float) bars.getX() + (float) index * barWidth + 3.0f,
                                          (float) bars.getBottom() - height,
                                          barWidth - 6.0f,
                                          height);

        const auto isRoot = processorRef.getChord().root == index;
        g.setColour (isRoot ? accent : accentDim.withAlpha (0.55f));
        g.fillRoundedRectangle (bar, 2.0f);

        g.setColour (textSecondary.withAlpha (0.8f));
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (waives::chord::pitchClassName (index),
                    (int) bar.getX(), bars.getBottom() + 2, (int) bar.getWidth(), 12,
                    juce::Justification::centred, false);
    }
}

void MyFirstChordDetectorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (18);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (26));
    subtitleLabel.setBounds (header);

    area.removeFromBottom (58);

    auto controls = area.removeFromBottom (110);
    auto knob = controls.removeFromLeft (110);
    sensitivityLabel.setBounds (knob.removeFromTop (16));
    sensitivitySlider.setBounds (knob);
    bypassButton.setBounds (controls.removeFromTop (24).reduced (4, 0));

    chordLabel.setBounds (area.removeFromTop (juce::jmax (70, area.getHeight() - 24)));
    detailLabel.setBounds (area.removeFromTop (22));
}
