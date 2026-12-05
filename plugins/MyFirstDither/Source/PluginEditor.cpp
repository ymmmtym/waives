#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2433 };
    const juce::Colour backgroundBottom { 0xff0c1118 };
    const juce::Colour accent           { 0xff6fa8ff };
    const juce::Colour accentDim        { 0xff2f4b7a };
    const juce::Colour textPrimary      { 0xffe8eef8 };
    const juce::Colour textSecondary    { 0xff8b9ab4 };

    void styleChoiceLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centredLeft);
    }

    void styleComboBox (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff141c27));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, accentDim);
        box.setColour (juce::ComboBox::arrowColourId, accent);
        box.setColour (juce::ComboBox::focusedOutlineColourId, accent);
        box.setJustificationType (juce::Justification::centredLeft);
    }

    // The staircase is drawn at a zoom where a handful of LSBs fill the panel,
    // so the difference between 16 and 24 bit is visible rather than theoretical.
    void drawQuantisationStaircase (juce::Graphics& g,
                                    juce::Rectangle<int> area,
                                    int bitDepth)
    {
        g.setColour (accentDim.withAlpha (0.25f));
        g.fillRoundedRectangle (area.toFloat(), 4.0f);
        g.setColour (accentDim.withAlpha (0.6f));
        g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

        auto plot = area.reduced (10).toFloat();
        const auto centreY = plot.getCentreY();
        const auto amplitude = plot.getHeight() * 0.36f;

        // Zoom so that a deeper word length shows a finer staircase.
        const auto steps = juce::jlimit (4.0f, 40.0f, 30.0f - (float) bitDepth);
        const auto lsbPixels = amplitude / steps;

        g.setColour (accentDim.withAlpha (0.3f));

        for (auto step = -steps; step <= steps; step += 1.0f)
            g.drawHorizontalLine ((int) std::round (centreY - step * lsbPixels),
                                  plot.getX(), plot.getRight());

        juce::Path curve;

        for (int x = 0; x <= (int) plot.getWidth(); ++x)
        {
            const auto phase = (float) x / juce::jmax (1.0f, plot.getWidth())
                               * juce::MathConstants<float>::twoPi * 2.0f;
            const auto quantised = std::round (std::sin (phase) * steps) * lsbPixels;

            const auto point = juce::Point<float> (plot.getX() + (float) x, centreY - quantised);

            if (x == 0)
                curve.startNewSubPath (point);
            else
                curve.lineTo (point);
        }

        g.setColour (accent);
        g.strokePath (curve, juce::PathStrokeType (1.5f));

        g.setColour (textSecondary.withAlpha (0.7f));
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText ("quantisation grid, zoomed", plot.toNearestInt().removeFromBottom (14),
                    juce::Justification::centredRight);
    }
}

MyFirstDitherAudioProcessorEditor::MyFirstDitherAudioProcessorEditor (
        MyFirstDitherAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (false, false);

    titleLabel.setText ("MyFirstDither", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("Bit-depth reduction, TPDF dither and noise shaping", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    styleChoiceLabel (depthChoice.label, "BIT DEPTH");
    styleChoiceLabel (modeChoice.label, "DITHER");

    styleComboBox (depthChoice.box);
    styleComboBox (modeChoice.box);

    depthChoice.box.setComponentID ("bitDepthBox");
    depthChoice.box.setTitle ("Bit depth");
    depthChoice.box.setDescription ("Output word length; 16 bit for CD, 24 bit for delivery.");
    depthChoice.box.setTooltip (depthChoice.box.getDescription());

    modeChoice.box.setComponentID ("modeBox");
    modeChoice.box.setTitle ("Dither mode");
    modeChoice.box.setDescription ("Off truncates, TPDF adds flat dither, Shaping moves the noise out of the midrange.");
    modeChoice.box.setTooltip (modeChoice.box.getDescription());

    addAndMakeVisible (depthChoice.label);
    addAndMakeVisible (depthChoice.box);
    addAndMakeVisible (modeChoice.label);
    addAndMakeVisible (modeChoice.box);

    // ComboBoxAttachment only syncs the selection, so the items come from the
    // parameters themselves and can never drift out of order.
    const auto fillItems = [] (juce::ComboBox& box, juce::RangedAudioParameter* parameter)
    {
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (parameter))
            box.addItemList (choice->getAllValueStrings(), 1);
    };

    fillItems (depthChoice.box, apvts.getParameter (ParamIDs::bitDepth));
    fillItems (modeChoice.box, apvts.getParameter (ParamIDs::mode));

    depthAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::bitDepth,
                                                            depthChoice.box);
    modeAttachment  = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::mode,
                                                            modeChoice.box);

    readoutLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                         12.0f, juce::Font::plain)));
    readoutLabel.setColour (juce::Label::textColourId, accent);
    readoutLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (readoutLabel);

    bypassButton.setComponentID ("bypassButton");
    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateReadout();
    setSize (560, 320);
    startTimerHz (4);
}

MyFirstDitherAudioProcessorEditor::~MyFirstDitherAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstDitherAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (64, 16.0f, (float) getWidth() - 16.0f);

    drawQuantisationStaircase (g, getLocalBounds().reduced (16).removeFromBottom (94),
                               processorRef.getBitDepth());
}

void MyFirstDitherAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (48);
    titleLabel.setBounds (header.removeFromTop (26));
    subtitleLabel.setBounds (header);

    area.removeFromTop (12);

    auto choices = area.removeFromTop (50);
    auto depthColumn = choices.removeFromLeft (180);
    depthChoice.label.setBounds (depthColumn.removeFromTop (16));
    depthChoice.box.setBounds (depthColumn.removeFromTop (30));

    choices.removeFromLeft (16);
    auto modeColumn = choices.removeFromLeft (220);
    modeChoice.label.setBounds (modeColumn.removeFromTop (16));
    modeChoice.box.setBounds (modeColumn.removeFromTop (30));

    area.removeFromTop (12);
    readoutLabel.setBounds (area.removeFromTop (20));

    bypassButton.setBounds (area.removeFromTop (30).removeFromLeft (110));

    juce::ignoreUnused (area);
}

//==============================================================================
void MyFirstDitherAudioProcessorEditor::timerCallback()
{
    updateReadout();
    repaint();
}

void MyFirstDitherAudioProcessorEditor::updateReadout()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    readoutLabel.setText ("LSB " + juce::String (processorRef.getQuantisationStepDb(), 1)
                              + " dBFS  |  "
                              + (sampleRate > 0.0 ? juce::String (sampleRate / 1000.0, 1) + " kHz"
                                                  : juce::String ("not prepared")),
                          juce::dontSendNotification);
}
