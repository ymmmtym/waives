#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2b2a };
    const juce::Colour backgroundBottom { 0xff0c1211 };
    const juce::Colour accent           { 0xff3fbfa0 };
    const juce::Colour accentDim        { 0xff1f4f45 };
    const juce::Colour textPrimary      { 0xffeef4f1 };
    const juce::Colour textSecondary    { 0xff8ba39c };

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
        slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    juce::Rectangle<int> curveArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }
}

MyFirstMatchEQAudioProcessorEditor::MyFirstMatchEQAudioProcessorEditor (
        MyFirstMatchEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 400, 1100, 720);

    titleLabel.setText ("MyFirstMatchEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, textSecondary);
    addAndMakeVisible (infoLabel);

    styleKnobLabel (amountLabel, "AMOUNT");
    styleKnobLabel (outputLabel, "OUTPUT");
    styleRotary (amountSlider);
    styleRotary (outputSlider);

    amountSlider.setTitle ("Amount");
    amountSlider.setTooltip ("How much of the learned correction curve is applied.");
    outputSlider.setTitle ("Output");
    outputSlider.setTooltip ("Output trim.");

    addAndMakeVisible (amountLabel);
    addAndMakeVisible (amountSlider);
    addAndMakeVisible (outputLabel);
    addAndMakeVisible (outputSlider);

    amountAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::amount, amountSlider);
    outputAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::output, outputSlider);

    for (auto* button : { &learnReferenceButton, &learnSourceButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (button);
    }

    learnReferenceAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::learnReference,
                                                                   learnReferenceButton);
    learnSourceAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::learnSource,
                                                                learnSourceButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass,
                                                           bypassButton);

    clearButton.setColour (juce::TextButton::buttonColourId, accentDim);
    clearButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    clearButton.setTooltip ("Forget both learned curves.");
    clearButton.onClick = [this]
    {
        if (auto* parameter = apvts.getParameter (ParamIDs::clear))
            parameter->setValueNotifyingHost (1.0f);

        clearLatchHeld = true;
        clearLatchTicks = 0;
    };
    addAndMakeVisible (clearButton);

    setSize (620, 400);
    startTimerHz (20);
}

MyFirstMatchEQAudioProcessorEditor::~MyFirstMatchEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMatchEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = curveArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);
    g.drawHorizontalLine (area.getCentreY(), (float) area.getX(), (float) area.getRight());

    drawCurve (g, area.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMatchEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (100).withSizeKeepingCentre (90, 24));

    area.removeFromTop (150 + 8);

    auto buttons = area.removeFromTop (28);
    const auto buttonWidth = buttons.getWidth() / 4;
    learnReferenceButton.setBounds (buttons.removeFromLeft (buttonWidth).reduced (4, 0));
    learnSourceButton.setBounds (buttons.removeFromLeft (buttonWidth).reduced (4, 0));
    clearButton.setBounds (buttons.removeFromLeft (buttonWidth).reduced (4, 0));

    area.removeFromTop (8);

    auto knobs = area;
    auto amountCell = knobs.removeFromLeft (knobs.getWidth() / 2).reduced (8);
    auto outputCell = knobs.reduced (8);

    amountLabel.setBounds (amountCell.removeFromTop (16));
    amountSlider.setBounds (amountCell);
    outputLabel.setBounds (outputCell.removeFromTop (16));
    outputSlider.setBounds (outputCell);
}

//==============================================================================
void MyFirstMatchEQAudioProcessorEditor::timerCallback()
{
    if (clearLatchHeld && ++clearLatchTicks > 4)
        releaseClearLatch();

    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (
        juce::String (sampleRate > 0.0 ? sampleRate / 1000.0 : 0.0, 1) + " kHz  |  "
            + (processorRef.hasReference() ? "reference learned" : "no reference") + "  |  "
            + (processorRef.hasSource() ? "source learned" : "no source"),
        juce::dontSendNotification);

    repaint (curveArea (getLocalBounds()));
}

void MyFirstMatchEQAudioProcessorEditor::releaseClearLatch()
{
    if (auto* parameter = apvts.getParameter (ParamIDs::clear))
        parameter->setValueNotifyingHost (0.0f);

    clearLatchHeld = false;
    clearLatchTicks = 0;
}

void MyFirstMatchEQAudioProcessorEditor::drawCurve (juce::Graphics& g,
                                                    juce::Rectangle<int> area) const
{
    const auto scale = (float) area.getHeight() * 0.5f / 12.0f;

    juce::Path curve;

    for (int band = 0; band < MyFirstMatchEQAudioProcessor::numBands; ++band)
    {
        const auto frequency = processorRef.getBandFrequency (band);

        if (frequency <= 0.0f)
            continue;

        const auto position = (float) band / (float) (MyFirstMatchEQAudioProcessor::numBands - 1);
        const auto x = (float) area.getX() + position * (float) area.getWidth();
        const auto y = (float) area.getCentreY()
                       - juce::jlimit (-12.0f, 12.0f, processorRef.getCurveDb (band)) * scale;

        if (curve.isEmpty())
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    auto labels = area.removeFromBottom (14);
    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("40 Hz", labels, juce::Justification::centredLeft);
    g.drawText ("+12 dB", area.removeFromTop (12), juce::Justification::centredRight);
    g.drawText ("16 kHz", labels, juce::Justification::centredRight);
}
