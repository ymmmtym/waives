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
    const juce::Colour inTune           { 0xff7bd88f };
    const juce::Colour slightlyOff      { 0xffe8c46a };
    const juce::Colour offPitch         { 0xffe07a6a };

    juce::Colour colourForCents (double cents)
    {
        const auto absolute = std::abs (cents);

        if (absolute <= 5.0)
            return inTune;

        if (absolute <= 20.0)
            return slightlyOff;

        return offPitch;
    }

    void styleLabel (juce::Label& label, const juce::String& text,
                     float height, juce::Colour colour)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (height, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, colour);
        label.setJustificationType (juce::Justification::centred);
    }
}

MyFirstTunerAudioProcessorEditor::MyFirstTunerAudioProcessorEditor (
        MyFirstTunerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (480, 340, 900, 620);

    titleLabel.setText ("MyFirstTuner", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                        12.0f, juce::Font::plain)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (statusLabel);

    styleLabel (noteLabel, "-", 64.0f, textPrimary);
    noteLabel.setComponentID ("noteLabel");
    addAndMakeVisible (noteLabel);

    styleLabel (frequencyLabel, "no signal", 15.0f, textSecondary);
    addAndMakeVisible (frequencyLabel);

    styleLabel (centsLabel, "", 15.0f, textSecondary);
    addAndMakeVisible (centsLabel);

    referenceCaption.setText ("REFERENCE", juce::dontSendNotification);
    referenceCaption.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    referenceCaption.setColour (juce::Label::textColourId, textSecondary);
    referenceCaption.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (referenceCaption);

    referenceSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    referenceSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 86, 18);
    referenceSlider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                         juce::MathConstants<float>::pi * 2.8f,
                                         true);
    referenceSlider.setComponentID ("referenceSlider");
    referenceSlider.setTitle ("Reference");
    referenceSlider.setDescription ("Pitch that the A4 note is tuned to. "
                                    "Orchestras often use 442 or 443 Hz.");
    referenceSlider.setTooltip (referenceSlider.getDescription());
    referenceSlider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    referenceSlider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
    referenceSlider.setColour (juce::Slider::thumbColourId, textPrimary);
    referenceSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    referenceSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    referenceSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

    if (auto* parameter = apvts.getParameter (ParamIDs::reference))
        referenceSlider.setDoubleClickReturnValue (
            true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

    addAndMakeVisible (referenceSlider);

    for (auto* button : { &muteButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (*button);
    }

    muteButton.setComponentID ("muteButton");
    bypassButton.setComponentID ("bypassButton");

    referenceAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::reference,
                                                               referenceSlider);
    muteAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::mute, muteButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (480, 340);
    startTimerHz (15);
}

MyFirstTunerAudioProcessorEditor::~MyFirstTunerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTunerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (46);
    area.removeFromTop (112);
    drawMeter (g, area.removeFromTop (54));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 104, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstTunerAudioProcessorEditor::drawMeter (juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (area.getWidth() < 120 || area.getHeight() < 24)
        return;

    const auto centreX = (float) area.getCentreX();
    const auto halfWidth = (float) area.getWidth() * 0.5f - 12.0f;
    const auto top = (float) area.getY() + 8.0f;
    const auto height = (float) area.getHeight() - 18.0f;
    const auto colour = reading.valid ? colourForCents (reading.cents) : textSecondary;

    g.setColour (textSecondary.withAlpha (0.35f));
    g.fillRoundedRectangle (centreX - halfWidth, top, halfWidth * 2.0f, height, 4.0f);

    for (const auto percent : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
    {
        const auto x = centreX + percent * halfWidth;
        g.setColour (std::abs (percent) < 0.001f ? textPrimary.withAlpha (0.7f)
                                                 : textSecondary.withAlpha (0.4f));
        g.drawVerticalLine ((int) x, top + 2.0f, top + height - 2.0f);
    }

    if (! reading.valid)
        return;

    const auto clampedCents = juce::jlimit (-50.0, 50.0, reading.cents);
    const auto x = centreX + (float) (clampedCents / 50.0) * halfWidth;

    g.setColour (colour);
    g.fillRoundedRectangle (x - 3.0f, top - 3.0f, 6.0f, height + 6.0f, 3.0f);
}

void MyFirstTunerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromLeft (header.getWidth() / 2));
    statusLabel.setBounds (header);

    auto display = area.removeFromTop (112);
    noteLabel.setBounds (display.removeFromTop (74));
    frequencyLabel.setBounds (display.removeFromTop (20));
    centsLabel.setBounds (display.removeFromTop (18));

    auto footer = area.removeFromBottom (88);
    auto referenceCell = footer.removeFromLeft (128);
    referenceCaption.setBounds (referenceCell.removeFromTop (16));
    referenceSlider.setBounds (referenceCell);

    footer.removeFromLeft (12);
    auto buttons = footer.withSizeKeepingCentre (footer.getWidth(), 64);
    muteButton.setBounds (buttons.removeFromTop (30));
    bypassButton.setBounds (buttons.removeFromTop (30));
}

//==============================================================================
void MyFirstTunerAudioProcessorEditor::timerCallback()
{
    reading = processorRef.readPitch();

    const auto sampleRate = processorRef.getCurrentSampleRate();

    statusLabel.setText (sampleRate > 0.0
                             ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                   + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                             : "not prepared",
                         juce::dontSendNotification);

    if (reading.valid)
    {
        const auto octave = reading.midiNote / 12 - 1;
        noteLabel.setText (juce::String (waives::tuner::noteName (reading.midiNote))
                               + juce::String (octave),
                           juce::dontSendNotification);
        noteLabel.setColour (juce::Label::textColourId, colourForCents (reading.cents));
        frequencyLabel.setText (juce::String (reading.frequency, 1) + " Hz  |  "
                                    + juce::String (reading.confidence * 100.0, 0) + " %",
                                juce::dontSendNotification);
        frequencyLabel.setColour (juce::Label::textColourId, textPrimary);
        centsLabel.setText ((reading.cents >= 0.0 ? "+" : "")
                                + juce::String (reading.cents, 1) + " cents",
                            juce::dontSendNotification);
        centsLabel.setColour (juce::Label::textColourId, colourForCents (reading.cents));
    }
    else
    {
        noteLabel.setText ("-", juce::dontSendNotification);
        noteLabel.setColour (juce::Label::textColourId, textSecondary);
        frequencyLabel.setText ("no signal", juce::dontSendNotification);
        frequencyLabel.setColour (juce::Label::textColourId, textSecondary);
        centsLabel.setText ("play a single note", juce::dontSendNotification);
        centsLabel.setColour (juce::Label::textColourId, textSecondary);
    }

    repaint();
}
