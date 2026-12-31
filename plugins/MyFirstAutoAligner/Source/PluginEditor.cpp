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

    void styleToggle (juce::ToggleButton& button)
    {
        button.setColour (juce::ToggleButton::textColourId, textPrimary);
        button.setColour (juce::ToggleButton::tickColourId, accent);
    }
}

MyFirstAutoAlignerAudioProcessorEditor::MyFirstAutoAlignerAudioProcessorEditor (
        MyFirstAutoAlignerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (420, 260, 780, 480);

    titleLabel.setText ("MyFirstAutoAligner", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (21.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    detectedLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                          15.0f, juce::Font::bold)));
    detectedLabel.setColour (juce::Label::textColourId, accent);
    detectedLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (detectedLabel);

    styleLabel (trimLabel, "TRIM");
    addAndMakeVisible (trimLabel);

    trimSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    trimSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
    trimSlider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                    juce::MathConstants<float>::pi * 2.8f,
                                    true);
    trimSlider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    trimSlider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
    trimSlider.setColour (juce::Slider::thumbColourId, textPrimary);
    trimSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    trimSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    trimSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    trimSlider.setComponentID ("trimSlider");
    trimSlider.setTitle ("Trim");
    trimSlider.setDescription ("Manual offset added to the measured one. Positive values delay "
                               "the right channel, negative values delay the left.");
    trimSlider.setTooltip (trimSlider.getDescription());

    if (auto* parameter = apvts.getParameter (ParamIDs::trim))
        trimSlider.setDoubleClickReturnValue (true,
                                              parameter->convertFrom0to1 (parameter->getDefaultValue()));

    addAndMakeVisible (trimSlider);
    trimAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::trim, trimSlider);

    styleLabel (polarityLabel, "POLARITY");
    addAndMakeVisible (polarityLabel);

    polarityBox.setComponentID ("polarityBox");
    polarityBox.setTitle ("Polarity");
    polarityBox.setDescription ("Auto follows the sign of the measured correlation.");
    polarityBox.setTooltip (polarityBox.getDescription());
    polarityBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    polarityBox.setColour (juce::ComboBox::textColourId, textPrimary);
    polarityBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    polarityBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (polarityBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::polarity)))
        polarityBox.addItemList (parameter->getAllValueStrings(), 1);

    polarityAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::polarity,
                                                               polarityBox);

    styleToggle (autoButton);
    autoButton.setComponentID ("autoButton");
    autoButton.setTitle ("Auto");
    autoButton.setDescription ("Keep measuring the offset while audio plays.");
    autoButton.setTooltip (autoButton.getDescription());
    addAndMakeVisible (autoButton);
    autoAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::autoAlign, autoButton);

    styleToggle (bypassButton);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (420, 260);
    startTimerHz (10);
}

MyFirstAutoAlignerAudioProcessorEditor::~MyFirstAutoAlignerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoAlignerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoAlignerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    autoButton.setBounds (footer.removeFromRight (100).withSizeKeepingCentre (90, 24));

    detectedLabel.setBounds (area.removeFromBottom (28));

    auto knobRow = area;
    auto trimCell = knobRow.removeFromLeft (juce::jmin (150, knobRow.getWidth() / 2));
    trimLabel.setBounds (trimCell.removeFromTop (16));
    trimSlider.setBounds (trimCell);

    auto polarityCell = knobRow.withSizeKeepingCentre (juce::jmin (170, knobRow.getWidth()), 56);
    polarityLabel.setBounds (polarityCell.removeFromTop (16));
    polarityBox.setBounds (polarityCell.removeFromTop (28));
}

//==============================================================================
void MyFirstAutoAlignerAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto delay = processorRef.getDetectedDelayMs();
    const auto correlation = processorRef.getCorrelation();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  search ±"
                                 + juce::String (processorRef.getSearchRangeMs(), 1) + " ms"
                           : "not prepared",
                       juce::dontSendNotification);

    const auto direction = delay > 0.01 ? "  (left delayed)"
                        : delay < -0.01 ? "  (right delayed)"
                                        : "  (aligned)";

    detectedLabel.setText ("OFFSET  " + juce::String (delay, 2) + " ms" + direction
                               + "     CORR  " + juce::String (correlation, 2),
                           juce::dontSendNotification);
}
