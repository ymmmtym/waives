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
    const juce::Colour warning          { 0xffe0897a };

    void styleLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }
}

MyFirstStereoAlignerAudioProcessorEditor::MyFirstStereoAlignerAudioProcessorEditor (
        MyFirstStereoAlignerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 340, 960, 620);

    titleLabel.setText ("MyFirstStereoAligner", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    correlationLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                             18.0f, juce::Font::bold)));
    correlationLabel.setColour (juce::Label::textColourId, accent);
    correlationLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (correlationLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::plain)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    styleLabel (delayLabel, "DELAY");
    delaySlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    delaySlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
    delaySlider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                     juce::MathConstants<float>::pi * 2.8f,
                                     true);
    delaySlider.setComponentID ("delaySlider");
    delaySlider.setTitle ("Delay");
    delaySlider.setDescription ("Extra delay applied to the selected channel, on top of the "
                                "fixed 20 ms lookahead.");
    delaySlider.setTooltip (delaySlider.getDescription());
    delaySlider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    delaySlider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
    delaySlider.setColour (juce::Slider::thumbColourId, textPrimary);
    delaySlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    delaySlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    delaySlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

    if (auto* parameter = apvts.getParameter (ParamIDs::delay))
        delaySlider.setDoubleClickReturnValue (true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

    addAndMakeVisible (delayLabel);
    addAndMakeVisible (delaySlider);
    delayAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::delay, delaySlider);

    styleLabel (channelLabel, "DELAY CHANNEL");
    styleLabel (polarityLabel, "POLARITY");

    const auto styleBox = [] (juce::ComboBox& box, const char* componentID,
                              const char* title, const char* description)
    {
        box.setComponentID (componentID);
        box.setTitle (title);
        box.setDescription (description);
        box.setTooltip (description);
        box.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, accentDim);
        box.setColour (juce::ComboBox::arrowColourId, accent);
    };

    styleBox (channelBox, "channelBox", "Delay channel",
              "Which channel is delayed relative to the other one.");
    styleBox (polarityBox, "polarityBox", "Polarity",
              "Invert one or both channels to check the null when aligning two mics.");

    addAndMakeVisible (channelLabel);
    addAndMakeVisible (channelBox);
    addAndMakeVisible (polarityLabel);
    addAndMakeVisible (polarityBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (ParamIDs::channel)))
        channelBox.addItemList (parameter->getAllValueStrings(), 1);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (ParamIDs::polarity)))
        polarityBox.addItemList (parameter->getAllValueStrings(), 1);

    channelAttachment  = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::channel, channelBox);
    polarityAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::polarity, polarityBox);

    autoAlignButton.setComponentID ("autoAlignButton");
    autoAlignButton.setTitle ("Auto Align");
    autoAlignButton.setDescription ("Measure the offset between the channels and apply it.");
    autoAlignButton.setTooltip (autoAlignButton.getDescription());
    autoAlignButton.setColour (juce::TextButton::buttonColourId, accentDim);
    autoAlignButton.setColour (juce::TextButton::textColourOnId, textPrimary);
    autoAlignButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    autoAlignButton.onClick = [this]
    {
        processorRef.performAutoAlign();
        timerCallback();
    };
    addAndMakeVisible (autoAlignButton);

    bypassButton.setComponentID ("bypassButton");
    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 340);
    startTimerHz (10);
}

MyFirstStereoAlignerAudioProcessorEditor::~MyFirstStereoAlignerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstStereoAlignerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstStereoAlignerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (48);
    auto headerRight = header.removeFromRight (180);

    titleLabel.setBounds (header.removeFromTop (28));
    infoLabel.setBounds (header);
    correlationLabel.setBounds (headerRight);

    auto footer = area.removeFromBottom (46);
    autoAlignButton.setBounds (footer.removeFromLeft (140).withSizeKeepingCentre (140, 28));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    statusLabel.setBounds (footer.reduced (12, 0));

    auto knobRow = area.removeFromTop (juce::jmax (0, area.getHeight() - 80));
    auto knobCell = knobRow.withSizeKeepingCentre (170, knobRow.getHeight()).reduced (8, 0);
    delayLabel.setBounds (knobCell.removeFromTop (16));
    delaySlider.setBounds (knobCell);

    area.removeFromTop (8);

    auto choiceRow = area.removeFromTop (64);
    auto leftCell = choiceRow.removeFromLeft (choiceRow.getWidth() / 2).reduced (8, 0);
    channelLabel.setBounds (leftCell.removeFromTop (16));
    channelBox.setBounds (leftCell.removeFromTop (28));

    auto rightCell = choiceRow.reduced (8, 0);
    polarityLabel.setBounds (rightCell.removeFromTop (16));
    polarityBox.setBounds (rightCell.removeFromTop (28));
}

//==============================================================================
void MyFirstStereoAlignerAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto correlation = processorRef.getCorrelation();

    correlationLabel.setText ("CORR  " + juce::String (correlation >= 0.0f ? "+" : "")
                                  + juce::String (correlation, 2),
                              juce::dontSendNotification);
    correlationLabel.setColour (juce::Label::textColourId,
                                correlation < -0.1f ? warning : accent);

    statusLabel.setText (processorRef.getLastAlignStatus(), juce::dontSendNotification);

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  latency "
                                 + juce::String (processorRef.getFixedLatencySamples()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
