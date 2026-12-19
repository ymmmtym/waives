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

    constexpr double graphLowHz  = 20.0;
    constexpr double graphHighHz = 20000.0;

    constexpr int headerHeight = 44;
    constexpr int footerHeight = 36;
    constexpr int knobHeight   = 130;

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
        { ParamIDs::tilt,  "TILT",  "Display tilt", "Tilt of the displayed spectrum around 1 kHz, in dB per octave." },
        { ParamIDs::range, "RANGE", "Dynamic range", "How many dB below full scale the colour map covers." },
        { ParamIDs::speed, "SPEED", "Scroll speed",  "Waterfall columns drawn per second." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> graphArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16)
                         .withTrimmedTop (headerHeight)
                         .withTrimmedBottom (footerHeight + knobHeight);
    }

    struct ColourStop
    {
        float position;
        juce::uint8 red, green, blue;
    };

    constexpr ColourStop colourStops[] = {
        { 0.00f,   6,   8,  24 },
        { 0.28f,  24,  52, 148 },
        { 0.55f,  26, 178, 200 },
        { 0.78f, 246, 224,  74 },
        { 1.00f, 255, 255, 255 },
    };
}

MyFirstSpectrogramAudioProcessorEditor::MyFirstSpectrogramAudioProcessorEditor (
        MyFirstSpectrogramAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 460, 1400, 900);

    titleLabel.setText ("MyFirstSpectrogram", juce::dontSendNotification);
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

    freezeButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    freezeButton.setColour (juce::ToggleButton::tickColourId, accent);
    freezeButton.setTooltip ("Stop the waterfall so a resonance or an edit can be read.");
    addAndMakeVisible (freezeButton);
    freezeAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::freeze, freezeButton);

    latest.fill (waives::spectrogram::Analyzer::minimumDb);

    setSize (760, 520);
    startTimerHz (30);
}

MyFirstSpectrogramAudioProcessorEditor::~MyFirstSpectrogramAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSpectrogramAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto graph = graphArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (graph.toFloat(), 4.0f, 1.0f);

    drawWaterfall (g, graph.reduced (1));

    g.setFont (juce::Font (juce::FontOptions (10.0f)));

    for (const auto frequency : { 100.0, 1000.0, 10000.0 })
    {
        const auto proportion = std::log (frequency / graphLowHz)
                                / std::log (graphHighHz / graphLowHz);
        const auto y = graph.getBottom() - (int) (proportion * (double) graph.getHeight());

        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.drawHorizontalLine (y, (float) graph.getX(), (float) graph.getRight());
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.drawText (frequency >= 1000.0 ? juce::String (frequency / 1000.0, 0) + "k"
                                        : juce::String (frequency, 0),
                    graph.getX() + 4, y - 12, 40, 12,
                    juce::Justification::centredLeft);
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - footerHeight - knobHeight + 4,
                          16.0f, (float) getWidth() - 16.0f);
}

void MyFirstSpectrogramAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (footerHeight);
    freezeButton.setBounds (footer.removeFromRight (100).withSizeKeepingCentre (90, 24));

    area = area.removeFromBottom (knobHeight);

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    rebuildHistory (graphArea (getLocalBounds()).getWidth());
}

//==============================================================================
void MyFirstSpectrogramAudioProcessorEditor::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto elapsed = lastTickMs == 0 ? 0.0 : (double) (now - lastTickMs) / 1000.0;
    lastTickMs = now;

    const auto frozen = apvts.getRawParameterValue (ParamIDs::freeze)->load() > 0.5f;

    if (! frozen)
    {
        const auto speed = (double) apvts.getRawParameterValue (ParamIDs::speed)->load();
        columnsDue = juce::jmin (8.0, columnsDue + speed * juce::jlimit (0.0, 0.25, elapsed));

        const auto due = (int) columnsDue;
        columnsDue -= (double) due;

        for (int i = 0; i < due; ++i)
        {
            std::array<float, waives::spectrogram::numBins> frame {};

            // Without new audio the column repeats, so the picture scrolls at
            // the speed the user asked for rather than stuttering.
            if (processorRef.pullFrame (frame))
                latest = frame;

            pushColumn (latest);
        }
    }

    auto peakIndex = 0;

    for (int bin = 1; bin < (int) latest.size(); ++bin)
        if (latest[(size_t) bin] > latest[(size_t) peakIndex])
            peakIndex = bin;

    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto peakHz = sampleRate > 0.0
                            ? (double) peakIndex * sampleRate
                                  / (double) waives::spectrogram::fftSize
                            : 0.0;
    const auto speed = juce::jmax (1.0, (double) apvts.getRawParameterValue (ParamIDs::speed)->load());
    const auto windowSeconds = (double) numColumns / speed;

    infoLabel.setText (juce::String (peakHz >= 1000.0 ? peakHz / 1000.0 : peakHz, 1)
                           + (peakHz >= 1000.0 ? " kHz  " : " Hz  ")
                           + juce::String (latest[(size_t) peakIndex], 1) + " dB   |   "
                           + juce::String (windowSeconds, 1) + " s visible",
                       juce::dontSendNotification);

    repaint();
}

//==============================================================================
void MyFirstSpectrogramAudioProcessorEditor::rebuildHistory (int columns)
{
    columns = juce::jmax (2, columns);

    if (columns == numColumns && (int) history.size() == columns * waives::spectrogram::numBins)
        return;

    numColumns = columns;
    history.assign ((size_t) columns * (size_t) waives::spectrogram::numBins,
                    waives::spectrogram::Analyzer::minimumDb);
    writeColumn = 0;
}

void MyFirstSpectrogramAudioProcessorEditor::pushColumn (
        const std::array<float, waives::spectrogram::numBins>& bins)
{
    if (numColumns < 2
        || history.size() != (size_t) numColumns * (size_t) waives::spectrogram::numBins)
        return;

    std::copy (bins.begin(), bins.end(),
               history.begin() + (size_t) writeColumn * (size_t) waives::spectrogram::numBins);

    writeColumn = (writeColumn + 1) % numColumns;
}

juce::Colour MyFirstSpectrogramAudioProcessorEditor::colourFor (float db) const
{
    const auto rangeDb = juce::jmax (10.0f, apvts.getRawParameterValue (ParamIDs::range)->load());
    const auto position = juce::jlimit (0.0f, 1.0f, (db + rangeDb) / rangeDb);

    auto lower = colourStops[0];

    for (const auto& stop : colourStops)
    {
        if (position <= stop.position)
        {
            const auto span = juce::jmax (0.0001f, stop.position - lower.position);
            const auto mix = juce::jlimit (0.0f, 1.0f, (position - lower.position) / span);
            const auto blend = [mix] (juce::uint8 from, juce::uint8 to)
            {
                return (juce::uint8) ((float) from + mix * ((float) to - (float) from));
            };

            return juce::Colour (blend (lower.red, stop.red),
                                 blend (lower.green, stop.green),
                                 blend (lower.blue, stop.blue));
        }

        lower = stop;
    }

    return juce::Colour (colourStops[4].red, colourStops[4].green, colourStops[4].blue);
}

void MyFirstSpectrogramAudioProcessorEditor::drawWaterfall (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto width  = area.getWidth();
    const auto height = area.getHeight();

    if (width <= 1 || height <= 1 || numColumns < 2)
        return;

    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
        return;

    juce::Image image (juce::Image::RGB, width, height, false);
    juce::Image::BitmapData data (image, juce::Image::BitmapData::writeOnly);

    std::vector<int> rowBin ((size_t) height);

    for (int y = 0; y < height; ++y)
    {
        // Top of the graph is 20 kHz; the axis is logarithmic.
        const auto proportion = 1.0 - (double) y / (double) juce::jmax (1, height - 1);
        const auto frequency = graphLowHz * std::pow (graphHighHz / graphLowHz, proportion);

        rowBin[(size_t) y] = juce::jlimit (0, waives::spectrogram::numBins - 1,
                                           (int) std::round (frequency
                                                             * (double) waives::spectrogram::fftSize
                                                             / sampleRate));
    }

    for (int y = 0; y < height; ++y)
    {
        const auto bin = rowBin[(size_t) y];
        auto* pixel = data.getPixelPointer (0, y);

        for (int x = 0; x < width; ++x)
        {
            const auto column = (writeColumn - width + x + 2 * numColumns) % numColumns;
            const auto colour = colourFor (history[(size_t) column
                                                   * (size_t) waives::spectrogram::numBins
                                                   + (size_t) bin]);

            pixel[0] = colour.getRed();
            pixel[1] = colour.getGreen();
            pixel[2] = colour.getBlue();
            pixel += data.pixelStride;
        }
    }

    g.drawImageAt (image, area.getX(), area.getY());
}
