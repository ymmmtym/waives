#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour background   { 0xff14181d };
    const juce::Colour panel        { 0xff1e242b };
    const juce::Colour outline      { 0xff323b45 };
    const juce::Colour text         { 0xffd8e0e8 };
    const juce::Colour mutedText    { 0xff8b98a5 };
    const juce::Colour sampleColour { 0xff4fa3ff };
    const juce::Colour truePeakColour { 0xffff9f43 };
    const juce::Colour overColour   { 0xffe74c3c };

    constexpr float minDb = -60.0f;
    constexpr float maxDb = 6.0f;

    // dB per second the bars fall at when Hold is off.
    constexpr float releaseDbPerSecond = 18.0f;
    constexpr int   framesPerSecond = 30;

    float normalise (float db) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, juce::jmap (db, minDb, maxDb, 0.0f, 1.0f));
    }

    juce::String formatDb (float db, const juce::String& unit)
    {
        return db <= minDb ? juce::String ("-inf ") + unit : juce::String (db, 1) + " " + unit;
    }
}

//==============================================================================
MyFirstTruePeakMeterAudioProcessorEditor::MyFirstTruePeakMeterAudioProcessorEditor (
    MyFirstTruePeakMeterAudioProcessor& processor)
    : AudioProcessorEditor (&processor),
      processorRef (processor),
      apvts (processor.getValueTreeState())
{
    titleLabel.setText ("TRUE PEAK METER", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, text);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    for (auto* readout : { &sampleReadout, &truePeakReadout })
    {
        readout->setFont (juce::Font (juce::FontOptions (13.0f)));
        readout->setColour (juce::Label::textColourId, text);
        readout->setJustificationType (juce::Justification::centred);
        addAndMakeVisible (readout);
    }

    sampleReadout.setText ("-inf dBFS", juce::dontSendNotification);
    truePeakReadout.setText ("-inf dBTP", juce::dontSendNotification);

    referenceLabel.setText ("Reference", juce::dontSendNotification);
    referenceLabel.setColour (juce::Label::textColourId, mutedText);
    referenceLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (referenceLabel);

    referenceSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    referenceSlider.setTextBoxStyle (juce::Slider::TextBoxRight, true, 66, 18);
    referenceSlider.setColour (juce::Slider::textBoxTextColourId, text);
    referenceSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (referenceSlider);
    referenceAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        apvts, ParamIDs::reference, referenceSlider);

    holdButton.setColour (juce::ToggleButton::textColourId, text);
    holdButton.setColour (juce::ToggleButton::tickColourId, truePeakColour);
    addAndMakeVisible (holdButton);
    holdAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
        apvts, ParamIDs::hold, holdButton);

    resetButton.setColour (juce::TextButton::buttonColourId, panel);
    resetButton.setColour (juce::TextButton::textColourOffId, text);
    resetButton.onClick = [safe = juce::Component::SafePointer<MyFirstTruePeakMeterAudioProcessorEditor> (this)]
    {
        if (safe == nullptr)
            return;

        safe->processorRef.readAndClearPeaks();
        safe->displayedSampleDb = minDb;
        safe->displayedTruePeakDb = minDb;
        safe->sampleReadout.setText ("-inf dBFS", juce::dontSendNotification);
        safe->truePeakReadout.setText ("-inf dBTP", juce::dontSendNotification);
        safe->repaint();
    };
    addAndMakeVisible (resetButton);

    setSize (380, 260);
    startTimerHz (framesPerSecond);
}

MyFirstTruePeakMeterAudioProcessorEditor::~MyFirstTruePeakMeterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTruePeakMeterAudioProcessorEditor::timerCallback()
{
    const auto values = processorRef.readAndClearPeaks();
    const auto release = releaseDbPerSecond / (float) framesPerSecond;

    if (processorRef.isHoldingPeaks())
    {
        displayedSampleDb   = juce::jmax (displayedSampleDb, values.samplePeakDb);
        displayedTruePeakDb = juce::jmax (displayedTruePeakDb, values.truePeakDb);
    }
    else
    {
        displayedSampleDb   = juce::jmax (values.samplePeakDb, displayedSampleDb - release);
        displayedTruePeakDb = juce::jmax (values.truePeakDb, displayedTruePeakDb - release);
    }

    sampleReadout.setText (formatDb (displayedSampleDb, "dBFS"), juce::dontSendNotification);
    truePeakReadout.setText (formatDb (displayedTruePeakDb, "dBTP"), juce::dontSendNotification);

    repaint();
}

//==============================================================================
void MyFirstTruePeakMeterAudioProcessorEditor::drawMeter (juce::Graphics& g,
                                                          juce::Rectangle<float> area,
                                                          float levelDb,
                                                          juce::Colour colour,
                                                          const juce::String& caption) const
{
    g.setColour (panel);
    g.fillRoundedRectangle (area, 4.0f);

    const auto inner = area.reduced (6.0f, 6.0f);
    const auto fill = juce::jmax (0.0f, normalise (levelDb) * inner.getHeight());

    if (fill > 0.0f)
    {
        const auto bar = inner.removeFromBottom (fill);
        g.setColour (levelDb > 0.0f ? overColour : colour);
        g.fillRoundedRectangle (bar, 2.0f);
    }

    // Reference line: the level the material is aiming at, not a limit.
    const auto referenceY = area.getBottom() - 6.0f
                            - normalise (processorRef.getReferenceDb()) * (area.getHeight() - 12.0f);
    g.setColour (mutedText.withAlpha (0.8f));
    g.drawHorizontalLine (referenceY, area.getX() + 2.0f, area.getRight() - 2.0f);

    g.setColour (outline);
    g.drawRoundedRectangle (area, 4.0f, 1.0f);

    g.setColour (mutedText);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText (caption, area.withY (area.getBottom() + 4.0f).withHeight (14.0f),
                juce::Justification::centred, false);
}

void MyFirstTruePeakMeterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (background);

    auto area = getLocalBounds().toFloat().reduced (12.0f);
    area.removeFromTop (24.0f);

    const auto meterWidth = 64.0f;
    const auto gap = 28.0f;
    const auto metersTop = area.getY() + 6.0f;
    const auto metersHeight = area.getHeight() - 46.0f;

    auto leftMeter  = juce::Rectangle<float> (area.getX() + 24.0f, metersTop, meterWidth, metersHeight);
    auto rightMeter = leftMeter.translated (meterWidth + gap, 0.0f);

    drawMeter (g, leftMeter, displayedSampleDb, sampleColour, "SAMPLE");
    drawMeter (g, rightMeter, displayedTruePeakDb, truePeakColour, "TRUE PEAK");

    g.setColour (mutedText);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("0", juce::Rectangle<float> (leftMeter.getRight() + 2.0f, metersTop - 6.0f, 24.0f, 12.0f),
                juce::Justification::centredLeft, false);
    g.drawText ("-60", juce::Rectangle<float> (leftMeter.getRight() + 2.0f,
                                               leftMeter.getBottom() - 6.0f, 24.0f, 12.0f),
                juce::Justification::centredLeft, false);
}

void MyFirstTruePeakMeterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (12);

    titleLabel.setBounds (area.removeFromTop (24));

    area.removeFromTop (area.getHeight() - 76);

    auto readouts = area.removeFromTop (22);
    sampleReadout.setBounds (readouts.removeFromLeft (readouts.getWidth() / 2));
    truePeakReadout.setBounds (readouts);

    area.removeFromTop (6);

    auto controls = area.removeFromTop (24);
    referenceLabel.setBounds (controls.removeFromLeft (72));
    referenceSlider.setBounds (controls.removeFromLeft (128));
    controls.removeFromLeft (12);
    holdButton.setBounds (controls.removeFromLeft (70));
    resetButton.setBounds (controls.removeFromRight (78));
}
