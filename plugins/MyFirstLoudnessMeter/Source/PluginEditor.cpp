#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff23222c };
    const juce::Colour backgroundBottom { 0xff111116 };
    const juce::Colour accent           { 0xffe0a458 };
    const juce::Colour accentDim        { 0xff6d563a };
    const juce::Colour textPrimary      { 0xfff2eeea };
    const juce::Colour textSecondary    { 0xff9a958f };
    const juce::Colour overTarget       { 0xffe06c58 };

    constexpr float silentLufs = waives::dsp::LoudnessMeter::silenceLufs;

    juce::String formatLufs (float lufs)
    {
        return lufs <= silentLufs + 0.5f ? juce::String ("-inf")
                                         : juce::String (lufs, 1);
    }

    struct ReadoutSpec
    {
        const char* caption;
        const char* componentID;
    };

    constexpr ReadoutSpec readoutSpecs[] = {
        { "MOMENTARY  (400 ms)", "momentaryValue" },
        { "SHORT-TERM  (3 s)",   "shortTermValue" },
        { "INTEGRATED",          "integratedValue" },
        { "PEAK  (dBFS)",        "peakValue" },
    };

    static_assert (sizeof (readoutSpecs) / sizeof (readoutSpecs[0]) == 4,
                   "the readout list must match the label array");
}

MyFirstLoudnessMeterAudioProcessorEditor::MyFirstLoudnessMeterAudioProcessorEditor (
        MyFirstLoudnessMeterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 320, 1100, 700);

    titleLabel.setText ("MyFirstLoudnessMeter", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t index = 0; index < readouts.size(); ++index)
    {
        auto& readout = readouts[index];
        const auto& spec = readoutSpecs[index];

        readout.caption.setText (spec.caption, juce::dontSendNotification);
        readout.caption.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        readout.caption.setColour (juce::Label::textColourId, textSecondary);
        readout.caption.setJustificationType (juce::Justification::centredLeft);

        readout.value.setText ("-inf", juce::dontSendNotification);
        readout.value.setComponentID (spec.componentID);
        readout.value.setFont (juce::Font (juce::FontOptions (
            juce::Font::getDefaultMonospacedFontName(), 30.0f, juce::Font::bold)));
        readout.value.setColour (juce::Label::textColourId, textPrimary);
        readout.value.setJustificationType (juce::Justification::centredLeft);

        addAndMakeVisible (readout.caption);
        addAndMakeVisible (readout.value);
    }

    targetCaption.setText ("TARGET", juce::dontSendNotification);
    targetCaption.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    targetCaption.setColour (juce::Label::textColourId, textSecondary);
    targetCaption.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (targetCaption);

    targetSlider.setComponentID ("targetSlider");
    targetSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    targetSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 96, 20);
    targetSlider.setColour (juce::Slider::trackColourId, accentDim);
    targetSlider.setColour (juce::Slider::thumbColourId, accent);
    targetSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    targetSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    targetSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    targetSlider.setTooltip ("Reference loudness. The integrated readout turns red above it.");
    addAndMakeVisible (targetSlider);

    if (auto* parameter = apvts.getParameter (ParamIDs::target))
        targetSlider.setDoubleClickReturnValue (
            true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

    targetAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::target, targetSlider);

    resetButton.setComponentID ("resetButton");
    resetButton.setColour (juce::TextButton::buttonColourId, accentDim);
    resetButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    resetButton.setTooltip ("Clears the integrated measurement and starts again.");
    resetButton.onClick = [this] { processorRef.requestIntegratedReset(); };
    addAndMakeVisible (resetButton);

    updateInfoLabel();
    setSize (640, 360);
    startTimerHz (10);
}

MyFirstLoudnessMeterAudioProcessorEditor::~MyFirstLoudnessMeterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLoudnessMeterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 54, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstLoudnessMeterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (54);
    resetButton.setBounds (footer.removeFromRight (170).withSizeKeepingCentre (162, 26));
    auto targetRow = footer.removeFromRight (300);
    targetCaption.setBounds (targetRow.removeFromLeft (56));
    targetSlider.setBounds (targetRow.reduced (4, 0));

    infoLabel.setBounds (area.removeFromTop (22));

    constexpr int columns = 2;
    const auto rows = (int) (readouts.size() + columns - 1) / columns;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < readouts.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        readouts[index].caption.setBounds (cell.removeFromTop (18));
        readouts[index].value.setBounds (cell);
    }
}

//==============================================================================
void MyFirstLoudnessMeterAudioProcessorEditor::timerCallback()
{
    updateReadouts();
    updateInfoLabel();
}

void MyFirstLoudnessMeterAudioProcessorEditor::updateReadouts()
{
    momentaryDisplay  = processorRef.getMomentaryLufs();
    shortTermDisplay  = processorRef.getShortTermLufs();
    integratedDisplay = processorRef.getIntegratedLufs();
    peakDisplay       = processorRef.readPeakDb();

    const auto target = targetSlider.getValue();
    const auto over = integratedDisplay > target;

    readouts[0].value.setText (formatLufs (momentaryDisplay), juce::dontSendNotification);
    readouts[1].value.setText (formatLufs (shortTermDisplay), juce::dontSendNotification);
    readouts[2].value.setText (formatLufs (integratedDisplay), juce::dontSendNotification);
    readouts[3].value.setText (formatLufs (peakDisplay), juce::dontSendNotification);

    readouts[2].value.setColour (juce::Label::textColourId, over ? overTarget : textPrimary);
    readouts[3].value.setColour (juce::Label::textColourId, peakDisplay > -0.1f ? overTarget : textPrimary);
}

void MyFirstLoudnessMeterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                                 + "ITU-R BS.1770-4 K-weighting"
                           : "not prepared",
                       juce::dontSendNotification);

    statusLabel.setText ("Momentary / short-term / integrated loudness, sample peak",
                         juce::dontSendNotification);
}
