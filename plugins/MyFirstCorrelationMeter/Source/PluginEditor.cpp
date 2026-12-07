#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff182430 };
    const juce::Colour backgroundBottom { 0xff0b1118 };
    const juce::Colour accent           { 0xff5aa9e6 };
    const juce::Colour accentDim        { 0xff2b5673 };
    const juce::Colour warning          { 0xffe0705a };
    const juce::Colour textPrimary      { 0xffe6eef5 };
    const juce::Colour textSecondary    { 0xff8899a8 };

    juce::Rectangle<int> correlationArea (juce::Rectangle<int> bounds)
    {
        return bounds.removeFromTop (54).reduced (0, 8);
    }

    juce::Rectangle<int> widthArea (juce::Rectangle<int> bounds)
    {
        return bounds.removeFromTop (34).reduced (0, 6);
    }
}

MyFirstCorrelationMeterAudioProcessorEditor::MyFirstCorrelationMeterAudioProcessorEditor (
        MyFirstCorrelationMeterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (460, 300, 900, 600);

    titleLabel.setText ("MyFirstCorrelationMeter", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    correlationLabel.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
    correlationLabel.setColour (juce::Label::textColourId, textPrimary);
    correlationLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (correlationLabel);

    widthLabel.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    widthLabel.setColour (juce::Label::textColourId, textSecondary);
    widthLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (widthLabel);

    verdictLabel.setFont (juce::Font (juce::FontOptions (13.0f)));
    verdictLabel.setColour (juce::Label::textColourId, accent);
    verdictLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (verdictLabel);

    windowLabel.setText ("WINDOW", juce::dontSendNotification);
    windowLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    windowLabel.setColour (juce::Label::textColourId, textSecondary);
    windowLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (windowLabel);

    windowSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    windowSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 90, 20);
    windowSlider.setColour (juce::Slider::trackColourId, accent);
    windowSlider.setColour (juce::Slider::thumbColourId, textPrimary);
    windowSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    windowSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    windowSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    windowSlider.setComponentID ("windowSlider");
    windowSlider.setTitle ("Window");
    windowSlider.setDescription ("Averaging time for the correlation estimate.");
    windowSlider.setTooltip ("Averaging time for the correlation estimate.");
    addAndMakeVisible (windowSlider);

    windowAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::window, windowSlider);

    updateLabels();
    setSize (460, 300);
    startTimerHz (30);
}

MyFirstCorrelationMeterAudioProcessorEditor::~MyFirstCorrelationMeterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstCorrelationMeterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (52);   // title / status
    area.removeFromTop (24);   // correlation readout

    drawCorrelationBar (g, correlationArea (area));
    area.removeFromTop (22);   // width readout
    drawWidthBar (g, widthArea (area));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 54, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstCorrelationMeterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    // Mirrors the order in paint(): label, bar, label, bar.
    correlationLabel.setBounds (area.removeFromTop (24));
    area.removeFromTop (54);
    widthLabel.setBounds (area.removeFromTop (22));
    area.removeFromTop (34);

    verdictLabel.setBounds (area.removeFromTop (30));
    area.removeFromTop (12);

    auto windowRow = area.removeFromTop (26);
    windowLabel.setBounds (windowRow.removeFromLeft (64));
    windowSlider.setBounds (windowRow);
}

//==============================================================================
void MyFirstCorrelationMeterAudioProcessorEditor::timerCallback()
{
    const auto correlationValue = processorRef.getCorrelation();
    const auto widthValue = processorRef.getStereoWidthPercent();

    // A downward spike must be visible at once; the recovery is slower.
    correlationDisplay = correlationValue < correlationDisplay
                             ? correlationValue
                             : correlationDisplay + (correlationValue - correlationDisplay) * 0.15f;
    widthDisplay += (widthValue - widthDisplay) * 0.2f;

    updateLabels();
    repaint();
}

void MyFirstCorrelationMeterAudioProcessorEditor::updateLabels()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    statusLabel.setText (sampleRate > 0.0
                             ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                   + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                             : "not prepared",
                         juce::dontSendNotification);

    correlationLabel.setText ("CORRELATION  " + juce::String (correlationDisplay, 2),
                              juce::dontSendNotification);

    widthLabel.setText ("STEREO WIDTH  " + juce::String (widthDisplay, 0) + " %",
                        juce::dontSendNotification);

    const auto correlationValue = correlationDisplay;

    if (correlationValue < -0.2f)
    {
        verdictLabel.setText ("OUT OF PHASE — mono fold-down will cancel", juce::dontSendNotification);
        verdictLabel.setColour (juce::Label::textColourId, warning);
    }
    else if (correlationValue < 0.4f)
    {
        verdictLabel.setText ("WIDE — check the mono fold-down", juce::dontSendNotification);
        verdictLabel.setColour (juce::Label::textColourId, accent);
    }
    else
    {
        verdictLabel.setText ("MONO COMPATIBLE", juce::dontSendNotification);
        verdictLabel.setColour (juce::Label::textColourId, accent);
    }
}

void MyFirstCorrelationMeterAudioProcessorEditor::drawCorrelationBar (juce::Graphics& g,
                                                                     juce::Rectangle<int> area) const
{
    g.setColour (textSecondary.withAlpha (0.25f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    const auto centre = (float) area.getCentreX();

    // The needle maps -1..+1 to the full width; the fill starts at the centre.
    const auto position = juce::jlimit (0.0f, 1.0f, (correlationDisplay + 1.0f) * 0.5f);
    const auto x = (float) area.getX() + position * (float) area.getWidth();

    auto filled = area.toFloat();

    if (x >= centre)
        filled.setLeft (centre);
    else
        filled.setRight (centre);

    filled.setWidth (std::abs (x - centre));

    g.setColour (correlationDisplay < -0.2f ? warning : accent);
    g.fillRoundedRectangle (filled, 3.0f);

    g.setColour (textPrimary.withAlpha (0.7f));
    g.drawVerticalLine ((int) centre, (float) area.getY(), (float) area.getBottom());

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("-1", area.removeFromLeft (20), juce::Justification::centredLeft);
    g.drawText ("0", area.withSizeKeepingCentre (20, area.getHeight()), juce::Justification::centred);
    g.drawText ("+1", area.removeFromRight (20), juce::Justification::centredRight);
}

void MyFirstCorrelationMeterAudioProcessorEditor::drawWidthBar (juce::Graphics& g,
                                                                juce::Rectangle<int> area) const
{
    g.setColour (textSecondary.withAlpha (0.2f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    auto filled = area.toFloat();
    filled.setWidth (filled.getWidth() * juce::jlimit (0.0f, 1.0f, widthDisplay * 0.01f));

    g.setColour (accentDim.brighter (0.4f));
    g.fillRoundedRectangle (filled, 3.0f);
}
