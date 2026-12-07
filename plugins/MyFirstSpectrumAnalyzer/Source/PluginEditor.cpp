#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff161a2b };
    const juce::Colour backgroundBottom { 0xff07080f };
    const juce::Colour accent           { 0xff6ea8ff };
    const juce::Colour accentDim        { 0xff2c4674 };
    const juce::Colour textPrimary      { 0xffeef1f8 };
    const juce::Colour textSecondary    { 0xff8b93ab };

    constexpr double graphLowHz   = 20.0;
    constexpr double graphHighHz  = 20000.0;
    constexpr float  minimumDb    = -96.0f;
    constexpr float  maximumDb    = 0.0f;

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.2f,
                                    juce::MathConstants<float>::pi * 2.8f,
                                    true);
        slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
        slider.setColour (juce::Slider::rotarySliderOutlineColourId, textSecondary.withAlpha (0.3f));
        slider.setColour (juce::Slider::thumbColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxTextColourId, textPrimary);
        slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::tilt,      "TILT",      "Display tilt", "Tilt of the displayed spectrum around 1 kHz, in dB per octave." },
        { ParamIDs::smoothing, "SMOOTHING", "Smoothing",    "How much of the previous frame is kept in the display." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 2,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> graphArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).withTrimmedTop (44).withTrimmedBottom (166);
    }

    float binToDb (float value) { return juce::jlimit (minimumDb, maximumDb, value); }
}

MyFirstSpectrumAnalyzerAudioProcessorEditor::MyFirstSpectrumAnalyzerAudioProcessorEditor (
        MyFirstSpectrumAnalyzerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1200, 800);

    titleLabel.setText ("MyFirstSpectrumAnalyzer", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);
        knob.slider.setWantsKeyboardFocus (true);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);
    }

    peakHoldButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    peakHoldButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (peakHoldButton);
    peakHoldAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::peakHold,
                                                             peakHoldButton);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (720, 480);
    startTimerHz (30);
}

MyFirstSpectrumAnalyzerAudioProcessorEditor::~MyFirstSpectrumAnalyzerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSpectrumAnalyzerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto graph = graphArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (graph.toFloat(), 4.0f, 1.0f);

    g.setFont (juce::Font (juce::FontOptions (10.0f)));

    for (const auto frequency : { 100.0, 1000.0, 10000.0 })
    {
        const auto proportion = std::log (frequency / graphLowHz)
                                / std::log (graphHighHz / graphLowHz);
        const auto x = graph.getX() + (int) (proportion * (double) graph.getWidth());

        g.setColour (textSecondary.withAlpha (0.15f));
        g.drawVerticalLine (x, (float) graph.getY(), (float) graph.getBottom());
        g.setColour (textSecondary.withAlpha (0.6f));
        g.drawText (frequency >= 1000.0 ? juce::String (frequency / 1000.0, 0) + "k"
                                        : juce::String (frequency, 0),
                    x - 14, graph.getBottom() + 2, 28, 12,
                    juce::Justification::centred);
    }

    for (int db = -72; db <= -24; db += 24)
    {
        const auto y = graph.getY() + (int) ((double) (maximumDb - (float) db)
                                             / (double) (maximumDb - minimumDb)
                                             * (double) graph.getHeight());
        g.setColour (textSecondary.withAlpha (0.12f));
        g.drawHorizontalLine (y, (float) graph.getX(), (float) graph.getRight());
        g.setColour (textSecondary.withAlpha (0.6f));
        g.drawText (juce::String (db) + " dB", graph.getX() + 4, y - 11, 44, 12,
                    juce::Justification::centredLeft);
    }

    drawSpectrum (g, graph.reduced (1));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstSpectrumAnalyzerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (100).withSizeKeepingCentre (90, 24));
    peakHoldButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area = area.removeFromBottom (130);

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstSpectrumAnalyzerAudioProcessorEditor::timerCallback()
{
    if (processorRef.pullSpectrum (bins))
    {
        auto peakIndex = 0;
        auto peakDb = minimumDb;

        for (int i = 1; i < (int) bins.size(); ++i)
        {
            if (bins[(size_t) i] > peakDb)
            {
                peakDb = bins[(size_t) i];
                peakIndex = i;
            }
        }

        const auto sampleRate = processorRef.getCurrentSampleRate();
        const auto peakHz = sampleRate > 0.0
                                ? (double) peakIndex * sampleRate
                                      / (double) waives::spectrum::fftSize
                                : 0.0;

        infoLabel.setText (juce::String (peakHz >= 1000.0 ? peakHz / 1000.0 : peakHz, 1)
                               + (peakHz >= 1000.0 ? " kHz  " : " Hz  ")
                               + juce::String (peakDb, 1) + " dB",
                           juce::dontSendNotification);
    }

    repaint();
}

void MyFirstSpectrumAnalyzerAudioProcessorEditor::drawSpectrum (juce::Graphics& g,
                                                                juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 1 || area.getHeight() <= 1)
        return;

    juce::Path curve;
    const auto numBins = (int) bins.size();

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto proportion = (double) x / (double) juce::jmax (1, area.getWidth() - 1);
        const auto frequency = graphLowHz * std::pow (graphHighHz / graphLowHz, proportion);
        const auto bin = juce::jlimit (0, numBins - 1,
                                       (int) std::round (frequency
                                                         * (double) waives::spectrum::fftSize
                                                         / juce::jmax (1.0,
                                                                       processorRef.getCurrentSampleRate())));
        const auto db = binToDb (bins[(size_t) bin]);
        const auto y = (float) area.getY()
                       + (maximumDb - db) / (maximumDb - minimumDb) * (float) area.getHeight();

        if (x == 0)
            curve.startNewSubPath ((float) area.getX(), y);
        else
            curve.lineTo ((float) (area.getX() + x), y);
    }

    juce::Path filled (curve);
    filled.lineTo ((float) area.getRight(), (float) area.getBottom());
    filled.lineTo ((float) area.getX(), (float) area.getBottom());
    filled.closeSubPath();

    g.setColour (accent.withAlpha (0.18f));
    g.fillPath (filled);

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (1.5f));
}
