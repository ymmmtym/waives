#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2b2a };
    const juce::Colour backgroundBottom { 0xff0d1211 };
    const juce::Colour accent           { 0xff3fd1b0 };
    const juce::Colour accentDim        { 0xff1c5a4d };
    const juce::Colour textPrimary      { 0xffeef4f1 };
    const juce::Colour textSecondary    { 0xff8fa39c };

    constexpr float maximumGainDb = 12.0f;

    constexpr int headerHeight = 44;
    constexpr int footerHeight = 36;
    constexpr int scaleStripWidth = 30;
    constexpr int outputColumnWidth = 96;

    juce::Rectangle<int> bandArea (juce::Rectangle<int> bounds)
    {
        auto area = bounds.reduced (16);
        area.removeFromTop (headerHeight + 8);
        area.removeFromBottom (footerHeight);
        area.removeFromLeft (scaleStripWidth);
        area.removeFromRight (outputColumnWidth);
        return area;
    }

    // The part of a band slider that actually draws the handle: no caption
    // above it, no value box below it. Shared by layout and the dB scale so the
    // grid lines land on the right values.
    juce::Rectangle<int> bandTrackArea (juce::Rectangle<int> bounds)
    {
        auto area = bandArea (bounds).reduced (3, 0);
        area.removeFromTop (16);
        area.removeFromBottom (16);
        return area.reduced (8, 4);
    }

    float dbToY (juce::Rectangle<int> track, float gainDb)
    {
        return (float) track.getCentreY()
               - gainDb / maximumGainDb * (float) track.getHeight() * 0.5f;
    }

    void styleBandLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }

    juce::String bandCaption (std::size_t band)
    {
        const auto frequency = MyFirstGraphicEQAudioProcessor::bandFrequencies[band];

        if (frequency >= 1000.0f)
            return juce::String (frequency / 1000.0f, 0) + "k";

        return juce::String (frequency, frequency < 100.0f ? 1 : 0);
    }
}

MyFirstGraphicEQAudioProcessorEditor::MyFirstGraphicEQAudioProcessorEditor (
        MyFirstGraphicEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (660, 420, 1200, 760);

    titleLabel.setText ("MyFirstGraphicEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (1.1f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (std::size_t band = 0; band < numBands; ++band)
    {
        auto& slider = bandSliders[band];

        styleBandLabel (bandLabels[band], bandCaption (band));

        slider.setSliderStyle (juce::Slider::LinearVertical);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 52, 16);
        slider.setColour (juce::Slider::trackColourId, accent.withAlpha (0.75f));
        slider.setColour (juce::Slider::backgroundColourId, textSecondary.withAlpha (0.18f));
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);

        slider.setComponentID (juce::String (ParamIDs::bands[band]) + "Slider");
        slider.setTitle (bandLabels[band].getText());
        slider.setDescription (bandLabels[band].getText() + " band gain");
        slider.setTooltip (bandLabels[band].getText() + " band gain");
        slider.setWantsKeyboardFocus (true);

        if (auto* parameter = apvts.getParameter (ParamIDs::bands[band]))
            slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (bandLabels[band]);
        addAndMakeVisible (slider);

        bandAttachments[band] = std::make_unique<SliderAttachment> (apvts, ParamIDs::bands[band],
                                                                    slider);

        slider.onValueChange = [this] { repaint(); };
    }

    styleBandLabel (outputLabel, "OUTPUT");
    outputSlider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    outputSlider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
    outputSlider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                      juce::MathConstants<float>::pi * 2.8f, true);
    outputSlider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    outputSlider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
    outputSlider.setColour (juce::Slider::thumbColourId, textPrimary);
    outputSlider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
    outputSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    outputSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    outputSlider.setComponentID ("outputSlider");
    outputSlider.setTitle ("Output");
    outputSlider.setDescription ("Output trim applied after the bands.");
    outputSlider.setTooltip ("Output trim applied after the bands.");

    if (auto* parameter = apvts.getParameter (ParamIDs::output))
        outputSlider.setDoubleClickReturnValue (
            true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

    addAndMakeVisible (outputLabel);
    addAndMakeVisible (outputSlider);
    outputAttachment = std::make_unique<SliderAttachment> (apvts, ParamIDs::output, outputSlider);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (760, 480);
    startTimerHz (10);
}

MyFirstGraphicEQAudioProcessorEditor::~MyFirstGraphicEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstGraphicEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    drawScale (g);

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - footerHeight - 8, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstGraphicEQAudioProcessorEditor::drawScale (juce::Graphics& g) const
{
    const auto bands = bandArea (getLocalBounds());
    const auto track = bandTrackArea (getLocalBounds());

    const auto scale = std::array<float, 5> { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f };

    g.setFont (juce::Font (juce::FontOptions (10.0f)));

    for (const auto gainDb : scale)
    {
        const auto y = dbToY (track, gainDb);
        const auto zero = std::abs (gainDb) < 0.01f;

        g.setColour (zero ? textSecondary.withAlpha (0.45f) : textSecondary.withAlpha (0.18f));
        g.drawHorizontalLine ((int) y, (float) bands.getX(), (float) bands.getRight());

        g.setColour (zero ? textPrimary.withAlpha (0.8f) : textSecondary);
        g.drawText (juce::String ((int) gainDb), 0, (int) y - 7, scaleStripWidth - 4, 14,
                    juce::Justification::centredRight);
    }
}

void MyFirstGraphicEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (28));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (footerHeight);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (8);
    area.removeFromLeft (scaleStripWidth);

    auto outputColumn = area.removeFromRight (outputColumnWidth).reduced (4, 0);
    auto bands = area;

    const auto cellWidth = bands.getWidth() / (int) numBands;

    for (std::size_t band = 0; band < numBands; ++band)
    {
        auto cell = juce::Rectangle<int> (bands.getX() + (int) band * cellWidth, bands.getY(),
                                          cellWidth, bands.getHeight()).reduced (3, 0);

        bandLabels[band].setBounds (cell.removeFromTop (16));
        bandSliders[band].setBounds (cell);
    }

    outputLabel.setBounds (outputColumn.removeFromTop (16));
    outputSlider.setBounds (outputColumn.withTrimmedBottom (4));
}

//==============================================================================
void MyFirstGraphicEQAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstGraphicEQAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                                 + "  |  10 bands, Q 1.41"
                           : "not prepared",
                       juce::dontSendNotification);
}
