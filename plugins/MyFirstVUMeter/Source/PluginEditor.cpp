#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff182430 };
    const juce::Colour backgroundBottom { 0xff0b1118 };
    const juce::Colour accent           { 0xff5aa9e6 };
    const juce::Colour accentDim        { 0xff2b5673 };
    const juce::Colour meterGreen       { 0xff58c47a };
    const juce::Colour meterAmber       { 0xffe0b84c };
    const juce::Colour meterRed         { 0xffe0705a };
    const juce::Colour textPrimary      { 0xffe6eef5 };
    const juce::Colour textSecondary    { 0xff8899a8 };

    constexpr float minimumVu = -20.0f;
    constexpr float maximumVu = 3.0f;

    juce::String formatVu (float vu)
    {
        return vu <= -59.5f ? "-inf VU" : juce::String (vu, 1) + " VU";
    }

    juce::String formatPeak (float decibels)
    {
        return decibels <= -119.5f ? "-inf dBFS" : juce::String (decibels, 1) + " dBFS";
    }
}

MyFirstVUMeterAudioProcessorEditor::MyFirstVUMeterAudioProcessorEditor (
        MyFirstVUMeterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (480, 300, 960, 640);

    titleLabel.setText ("MyFirstVUMeter", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    for (int channel = 0; channel < 2; ++channel)
    {
        auto& channelLabel = channelLabels[channel];
        channelLabel.setText (channel == 0 ? "L" : "R", juce::dontSendNotification);
        channelLabel.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
        channelLabel.setColour (juce::Label::textColourId, textPrimary);
        channelLabel.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (channelLabel);

        auto& vuLabel = vuLabels[channel];
        vuLabel.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
        vuLabel.setColour (juce::Label::textColourId, textPrimary);
        vuLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (vuLabel);

        auto& peakLabel = peakLabels[channel];
        peakLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
        peakLabel.setColour (juce::Label::textColourId, textSecondary);
        peakLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (peakLabel);
    }

    calibrationLabel.setText ("0 VU =", juce::dontSendNotification);
    calibrationLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    calibrationLabel.setColour (juce::Label::textColourId, textSecondary);
    calibrationLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (calibrationLabel);

    calibrationSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    calibrationSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 100, 20);
    calibrationSlider.setColour (juce::Slider::trackColourId, accent);
    calibrationSlider.setColour (juce::Slider::thumbColourId, textPrimary);
    calibrationSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    calibrationSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    calibrationSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    calibrationSlider.setComponentID ("calibrationSlider");
    calibrationSlider.setTitle ("Calibration");
    calibrationSlider.setDescription ("The dBFS RMS level that reads 0 VU.");
    calibrationSlider.setTooltip ("The dBFS RMS level that reads 0 VU.");
    addAndMakeVisible (calibrationSlider);

    calibrationAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::calibration, calibrationSlider);

    updateLabels();
    setSize (560, 320);
    startTimerHz (30);
}

MyFirstVUMeterAudioProcessorEditor::~MyFirstVUMeterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstVUMeterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setFont (juce::Font (juce::FontOptions (9.0f)));
    g.setColour (textSecondary);

    for (int channel = 0; channel < 2; ++channel)
    {
        drawMeter (g, meterBounds[channel], channel);

        const auto& bar = meterBounds[channel];

        g.drawText ("-20", bar.getX(), bar.getBottom() + 1, 24, 11,
                    juce::Justification::centredLeft);
        g.drawText ("0", (int) vuToX (0.0f, bar) - 12, bar.getBottom() + 1, 24, 11,
                    juce::Justification::centred);
        g.drawText ("+3", bar.getRight() - 24, bar.getBottom() + 1, 24, 11,
                    juce::Justification::centredRight);
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 56, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstVUMeterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (54);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    area.removeFromTop (4);

    for (int channel = 0; channel < 2; ++channel)
    {
        auto row = area.removeFromTop (76);

        channelLabels[channel].setBounds (row.removeFromLeft (28));
        row.removeFromLeft (4);

        auto readouts = row.removeFromRight (190);
        vuLabels[channel].setBounds (readouts.removeFromTop (28));
        peakLabels[channel].setBounds (readouts.removeFromTop (24));

        row.removeFromRight (8);
        meterBounds[channel] = row.reduced (0, 8);
    }

    auto calibrationRow = getLocalBounds().reduced (16).removeFromBottom (26);
    calibrationLabel.setBounds (calibrationRow.removeFromLeft (48));
    calibrationSlider.setBounds (calibrationRow);
}

//==============================================================================
void MyFirstVUMeterAudioProcessorEditor::timerCallback()
{
    for (int channel = 0; channel < 2; ++channel)
    {
        vuDisplay[channel] = processorRef.getVuLevel (channel);

        const auto peak = processorRef.readPeakDb (channel);

        if (peak > peakDisplay[channel])
        {
            peakDisplay[channel] = peak;
            peakHoldTicks[channel] = 45;
        }
        else if (peakHoldTicks[channel] > 0)
        {
            --peakHoldTicks[channel];
        }
        else
        {
            peakDisplay[channel] = juce::jmax (-120.0f, peakDisplay[channel] - 0.6f);
        }
    }

    updateLabels();
    repaint();
}

void MyFirstVUMeterAudioProcessorEditor::updateLabels()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    statusLabel.setText (sampleRate > 0.0
                             ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                   + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                             : "not prepared",
                         juce::dontSendNotification);

    for (int channel = 0; channel < 2; ++channel)
    {
        vuLabels[channel].setText (formatVu (vuDisplay[channel]), juce::dontSendNotification);
        peakLabels[channel].setText ("PK " + formatPeak (peakDisplay[channel]),
                                     juce::dontSendNotification);
        peakLabels[channel].setColour (juce::Label::textColourId,
                                       peakDisplay[channel] > -1.0f ? meterRed : textSecondary);
    }
}

//==============================================================================
float MyFirstVUMeterAudioProcessorEditor::vuToX (float vu, juce::Rectangle<int> area) const
{
    const auto position = juce::jlimit (0.0f, 1.0f, (vu - minimumVu) / (maximumVu - minimumVu));

    return (float) area.getX() + position * (float) area.getWidth();
}

void MyFirstVUMeterAudioProcessorEditor::drawMeter (juce::Graphics& g,
                                                    juce::Rectangle<int> area,
                                                    int channel) const
{
    const auto bounds = area.toFloat();

    g.setColour (juce::Colour (0xff0a0f14));
    g.fillRoundedRectangle (bounds, 3.0f);

    const auto left = bounds.getX();
    const auto top = bounds.getY() + 2.0f;
    const auto height = bounds.getHeight() - 4.0f;

    const auto zeroX = vuToX (0.0f, area);
    const auto amberX = vuToX (2.0f, area);
    const auto right = bounds.getRight();

    g.setColour (meterGreen.withAlpha (0.18f));
    g.fillRect (juce::Rectangle<float> (left, top, juce::jmax (0.0f, zeroX - left), height));

    g.setColour (meterAmber.withAlpha (0.20f));
    g.fillRect (juce::Rectangle<float> (zeroX, top, juce::jmax (0.0f, amberX - zeroX), height));

    g.setColour (meterRed.withAlpha (0.22f));
    g.fillRect (juce::Rectangle<float> (amberX, top, juce::jmax (0.0f, right - amberX), height));

    // Scale marks; the labelled ones line up with the text in paint().
    for (int tick = (int) minimumVu; tick <= (int) maximumVu; ++tick)
    {
        const auto isMajor = tick == -20 || tick == -10 || tick == -5
                             || tick == 0 || tick == 2 || tick == 3;
        const auto x = vuToX ((float) tick, area);

        g.setColour (textSecondary.withAlpha (isMajor ? 0.65f : 0.25f));
        g.fillRect (x, top, 1.0f, isMajor ? height : height * 0.35f);
    }

    const auto levelX = vuToX (vuDisplay[channel], area);

    if (levelX > left)
    {
        g.setColour (vuDisplay[channel] > 2.0f ? meterRed
                                               : (vuDisplay[channel] > 0.0f ? meterAmber : meterGreen));
        g.fillRect (juce::Rectangle<float> (left, top + 3.0f, levelX - left, height - 6.0f));
    }

    if (peakDisplay[channel] > -119.0f)
    {
        const auto peakVu = peakDisplay[channel] - processorRef.getCalibrationDb();
        const auto peakX = vuToX (peakVu, area);

        g.setColour (textPrimary);
        g.fillRect (juce::Rectangle<float> (peakX - 1.0f, top, 2.0f, height));
    }

    g.setColour (accentDim);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 3.0f, 1.0f);
}
