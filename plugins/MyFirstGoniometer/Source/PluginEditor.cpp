#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundColour { 0xff14161a };
    const juce::Colour panelColour      { 0xff1c2027 };
    const juce::Colour gridColour       { 0xff2f3742 };
    const juce::Colour traceColour      { 0xff56d1a4 };
    const juce::Colour peakColour       { 0xffffc857 };
    const juce::Colour textColour       { 0xffd7dee8 };
    const juce::Colour mutedColour      { 0xff8a93a3 };

    // The trail is rebuilt at the editor's frame rate, so the decay parameter
    // (milliseconds) converts to a number of frames this way.
    constexpr float frameMilliseconds = 33.3f;
}

//==============================================================================
MyFirstGoniometerAudioProcessorEditor::MyFirstGoniometerAudioProcessorEditor (MyFirstGoniometerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setLookAndFeel (nullptr);

    titleLabel.setText ("Goniometer", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (17.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textColour);
    addAndMakeVisible (titleLabel);

    correlationLabel.setFont (juce::Font (juce::FontOptions (13.0f)));
    correlationLabel.setColour (juce::Label::textColourId, textColour);
    correlationLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (correlationLabel);

    widthLabel.setFont (juce::Font (juce::FontOptions (13.0f)));
    widthLabel.setColour (juce::Label::textColourId, textColour);
    widthLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (widthLabel);

    const auto configureSlider = [this] (juce::Slider& slider, juce::Label& label, const juce::String& text)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
        slider.setColour (juce::Slider::rotarySliderFillColourId, traceColour);
        slider.setColour (juce::Slider::thumbColourId, textColour);
        slider.setColour (juce::Slider::textBoxTextColourId, textColour);
        slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (slider);

        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (11.0f)));
        label.setColour (juce::Label::textColourId, mutedColour);
        label.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (label);
    };

    configureSlider (zoomSlider, zoomLabel, "ZOOM");
    configureSlider (decaySlider, decayLabel, "DECAY");
    configureSlider (holdSlider, holdLabel, "HOLD");

    zoomAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, ParamIDs::zoom, zoomSlider);
    decayAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, ParamIDs::decay, decaySlider);
    holdAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, ParamIDs::hold, holdSlider);

    pointScratch.resize ((size_t) MyFirstGoniometerAudioProcessor::displayCapacity);

    for (auto& frame : trail)
        frame.reserve ((size_t) pointsPerFrame);

    updateReadouts();

    setSize (400, 470);
    startTimerHz (30);
}

MyFirstGoniometerAudioProcessorEditor::~MyFirstGoniometerAudioProcessorEditor() = default;

//==============================================================================
void MyFirstGoniometerAudioProcessorEditor::timerCallback()
{
    auto& frame = trail[(size_t) trailHead];
    frame.clear();

    const auto count = processorRef.pullDisplayPoints (pointScratch.data(), (int) pointScratch.size());

    // Keep at most one frame's worth of points so the trail stays cheap to draw.
    const auto stride = juce::jmax (1, count / pointsPerFrame);

    for (int i = 0; i < count; i += stride)
        frame.push_back (pointScratch[(size_t) i]);

    trailHead = (trailHead + 1) % trailFrames;

    updateReadouts();
    repaint();
}

void MyFirstGoniometerAudioProcessorEditor::updateReadouts()
{
    const auto correlation = processorRef.getCorrelation();
    const auto peak = processorRef.getPeakCorrelation();
    const auto width = processorRef.getStereoWidthPercent();

    correlationLabel.setText ("CORR " + juce::String (correlation, 2)
                                  + "   PEAK " + juce::String (peak, 2),
                              juce::dontSendNotification);

    widthLabel.setText ("WIDTH " + juce::String (width, 0) + " %", juce::dontSendNotification);
}

//==============================================================================
void MyFirstGoniometerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (backgroundColour);

    auto bounds = getLocalBounds().reduced (12);

    auto scopeArea = bounds.withTrimmedTop (26).withTrimmedBottom (128);
    const auto size = juce::jmin (scopeArea.getWidth(), scopeArea.getHeight());
    scopeArea = scopeArea.withSizeKeepingCentre (size, size);

    drawScope (g, scopeArea);
    drawCorrelationBar (g, bounds.removeFromBottom (96).removeFromTop (14));
}

void MyFirstGoniometerAudioProcessorEditor::drawScope (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto centre = area.toFloat().getCentre();
    const auto radius = (float) area.getWidth() * 0.5f - 2.0f;

    g.setColour (panelColour);
    g.fillEllipse (area.toFloat());

    g.setColour (gridColour);

    for (int step = 1; step <= 2; ++step)
    {
        const auto scale = (float) step / 2.0f;
        g.drawEllipse (centre.x - radius * scale, centre.y - radius * scale,
                       radius * 2.0f * scale, radius * 2.0f * scale, 1.0f);
    }

    g.drawLine (centre.x - radius, centre.y, centre.x + radius, centre.y, 1.0f);
    g.drawLine (centre.x, centre.y - radius, centre.x, centre.y + radius, 1.0f);

    // The 45 degree lines are the hard left and hard right pan positions.
    const auto diagonal = radius * 0.70710678f;
    g.drawLine (centre.x - diagonal, centre.y - diagonal, centre.x + diagonal, centre.y + diagonal, 1.0f);
    g.drawLine (centre.x - diagonal, centre.y + diagonal, centre.x + diagonal, centre.y - diagonal, 1.0f);

    g.setColour (mutedColour);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("L", area.getX() + 2, (int) centre.y - 12, 12, 12, juce::Justification::centred);
    g.drawText ("R", area.getRight() - 14, (int) centre.y - 12, 12, 12, juce::Justification::centred);
    g.drawText ("M", (int) centre.x - 6, area.getY() + 2, 12, 12, juce::Justification::centred);
    g.drawText ("S", (int) centre.x - 6, area.getBottom() - 14, 12, 12, juce::Justification::centred);

    const auto gain = (float) juce::Decibels::decibelsToGain (zoomSlider.getValue());
    const auto decayFrames = juce::jlimit (1, trailFrames,
                                           (int) std::round ((float) decaySlider.getValue() / frameMilliseconds));

    for (int age = 0; age < decayFrames; ++age)
    {
        const auto index = (trailHead - 1 - age + 2 * trailFrames) % trailFrames;
        const auto& points = trail[(size_t) index];

        if (points.empty())
            continue;

        juce::Path path;

        for (const auto& point : points)
        {
            const auto x = juce::jlimit (-1.0f, 1.0f, point.x * gain);
            const auto y = juce::jlimit (-1.0f, 1.0f, point.y * gain);

            path.addEllipse (centre.x + x * radius - 1.0f, centre.y - y * radius - 1.0f, 2.0f, 2.0f);
        }

        const auto alpha = 1.0f - (float) age / (float) decayFrames;
        g.setColour (traceColour.withAlpha (0.15f + 0.8f * alpha * alpha));
        g.fillPath (path);
    }

    // Silence looks like an empty scope, so say so instead of showing a bare grid.
    constexpr float silence = 1.0e-6f;

    if (std::abs (processorRef.getCorrelation()) < silence
        && processorRef.getStereoWidthPercent() < silence)
    {
        g.setColour (mutedColour);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText ("no signal", area, juce::Justification::centred);
    }
}

void MyFirstGoniometerAudioProcessorEditor::drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area) const
{
    const auto bar = area.toFloat();

    g.setColour (panelColour);
    g.fillRoundedRectangle (bar, 2.0f);

    // Left half reads as out of phase, right half as mono-safe.
    g.setColour (juce::Colour (0xff8c3b3b));
    g.fillRect (bar.withWidth (bar.getWidth() * 0.5f).reduced (1.0f));
    g.setColour (juce::Colour (0xff2f6b4f));
    g.fillRect (bar.withTrimmedLeft (bar.getWidth() * 0.5f).reduced (1.0f));

    const auto toX = [&bar] (float value)
    {
        return bar.getX() + juce::jlimit (0.0f, 1.0f, (value + 1.0f) * 0.5f) * bar.getWidth();
    };

    g.setColour (gridColour);
    g.drawVerticalLine ((int) toX (0.0f), bar.getY(), bar.getBottom());

    g.setColour (peakColour.withAlpha (0.85f));
    g.fillRect (juce::Rectangle<float> (toX (processorRef.getPeakCorrelation()) - 1.0f, bar.getY(), 2.0f, bar.getHeight()));

    g.setColour (textColour);
    g.fillRect (juce::Rectangle<float> (toX (processorRef.getCorrelation()) - 1.5f,
                                        bar.getY() - 2.0f, 3.0f, bar.getHeight() + 4.0f));
}

//==============================================================================
void MyFirstGoniometerAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (12);

    titleLabel.setBounds (bounds.removeFromTop (24));

    bounds.removeFromTop (128);   // scope

    auto readouts = bounds.removeFromTop (18);
    correlationLabel.setBounds (readouts.removeFromLeft (readouts.getWidth() * 2 / 3));
    widthLabel.setBounds (readouts);

    auto controls = bounds.removeFromBottom (86);
    const auto columnWidth = controls.getWidth() / 3;

    const auto placeColumn = [] (juce::Rectangle<int> column, juce::Label& label, juce::Slider& slider)
    {
        label.setBounds (column.removeFromTop (14));
        slider.setBounds (column);
    };

    placeColumn (controls.removeFromLeft (columnWidth), zoomLabel, zoomSlider);
    placeColumn (controls.removeFromLeft (columnWidth), decayLabel, decaySlider);
    placeColumn (controls, holdLabel, holdSlider);
}
