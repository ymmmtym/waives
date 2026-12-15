#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff22303a };
    const juce::Colour backgroundBottom { 0xff0c1216 };
    const juce::Colour accent           { 0xff4fc3a1 };
    const juce::Colour accentDim        { 0xff2c6b5c };
    const juce::Colour textPrimary      { 0xffeef5f2 };
    const juce::Colour textSecondary    { 0xff8fa5a0 };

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
        { ParamIDs::highPass,  "HPF",      "High Pass",    "Cuts rumble and bass so the key tracks the part." },
        { ParamIDs::highPassQ, "HPF Q",    "High Pass Q",  "Resonance at the high pass corner." },
        { ParamIDs::lowPass,   "LPF",      "Low Pass",     "Cuts cymbal and sibilance bleed from the key." },
        { ParamIDs::lowPassQ,  "LPF Q",    "Low Pass Q",   "Resonance at the low pass corner." },
        { ParamIDs::output,    "OUTPUT",   "Output",       "Trim applied to the filtered key." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }

    // |H(e^jw)| for { b0, b1, b2, a1, a2 }, so the graph shows the same
    // response the audio thread is running.
    double magnitudeAt (const waives::dsp::Coefficients& coefficients, double omega)
    {
        const auto cosW  = std::cos (omega);
        const auto sinW  = std::sin (omega);
        const auto cos2W = std::cos (2.0 * omega);
        const auto sin2W = std::sin (2.0 * omega);

        const auto numeratorReal   = coefficients[0] + coefficients[1] * cosW + coefficients[2] * cos2W;
        const auto numeratorImag   = -(coefficients[1] * sinW + coefficients[2] * sin2W);
        const auto denominatorReal = 1.0 + coefficients[3] * cosW + coefficients[4] * cos2W;
        const auto denominatorImag = -(coefficients[3] * sinW + coefficients[4] * sin2W);

        const auto numerator   = std::sqrt (numeratorReal * numeratorReal
                                            + numeratorImag * numeratorImag);
        const auto denominator = std::sqrt (denominatorReal * denominatorReal
                                            + denominatorImag * denominatorImag);

        return denominator > 0.0 ? numerator / denominator : 0.0;
    }
}

MyFirstSidechainFilterAudioProcessorEditor::MyFirstSidechainFilterAudioProcessorEditor (
        MyFirstSidechainFilterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 420, 1100, 760);

    titleLabel.setText ("MyFirstSidechainFilter", juce::dontSendNotification);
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

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                 knob.slider);

        knob.slider.onValueChange = [this] { repaint (responseArea (getLocalBounds())); };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (620, 420);
    startTimerHz (10);
}

MyFirstSidechainFilterAudioProcessorEditor::~MyFirstSidechainFilterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSidechainFilterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    drawResponse (g, responseArea (getLocalBounds()));
}

void MyFirstSidechainFilterAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (16);

    auto header = bounds.removeFromTop (30);
    titleLabel.setBounds (header.removeFromLeft (300));
    bypassButton.setBounds (header.removeFromRight (90));

    bounds.removeFromTop (6);
    infoLabel.setBounds (bounds.removeFromTop (20));

    bounds.removeFromTop (150);
    bounds.removeFromTop (8);

    const auto knobWidth = bounds.getWidth() / (int) knobs.size();

    for (auto& knob : knobs)
    {
        auto cell = bounds.removeFromLeft (knobWidth).reduced (4);
        knob.label.setBounds (cell.removeFromTop (16));
        knob.slider.setBounds (cell);
    }
}

void MyFirstSidechainFilterAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstSidechainFilterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? "Insert in a sidechain / key path. Filtered key at "
                                 + juce::String (sampleRate / 1000.0, 1) + " kHz"
                           : "Insert in a sidechain / key path.",
                       juce::dontSendNotification);
}

void MyFirstSidechainFilterAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                               juce::Rectangle<int> area) const
{
    const auto sampleRate = processorRef.getCurrentSampleRate() > 0.0
                                ? processorRef.getCurrentSampleRate()
                                : 48000.0;

    const auto highPassHz = (double) apvts.getRawParameterValue (ParamIDs::highPass)->load();
    const auto highPassQ  = (double) apvts.getRawParameterValue (ParamIDs::highPassQ)->load();
    const auto lowPassHz  = (double) apvts.getRawParameterValue (ParamIDs::lowPass)->load();
    const auto lowPassQ   = (double) apvts.getRawParameterValue (ParamIDs::lowPassQ)->load();

    const auto highCoefficients = waives::dsp::highPass (sampleRate, highPassHz, highPassQ);
    const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, lowPassHz, lowPassQ);

    g.setColour (textSecondary.withAlpha (0.15f));
    g.drawRect (area);

    // 0 dB reference plus the octave grid, both drawn from the same mapping as
    // the curve so the labels and the trace cannot drift apart.
    constexpr double minHz = 20.0;
    constexpr double maxHz = 20000.0;
    constexpr double minDb = -36.0;
    constexpr double maxDb = 12.0;

    const auto xForHz = [area, minHz, maxHz] (double hz)
    {
        const auto normalised = std::log (hz / minHz) / std::log (maxHz / minHz);
        return (float) area.getX() + (float) normalised * (float) area.getWidth();
    };

    const auto yForDb = [area, minDb, maxDb] (double db)
    {
        const auto normalised = (db - minDb) / (maxDb - minDb);
        return (float) area.getBottom() - (float) normalised * (float) area.getHeight();
    };

    for (const auto hz : { 100.0, 1000.0, 10000.0 })
    {
        const auto x = xForHz (hz);
        g.setColour (textSecondary.withAlpha (0.12f));
        g.drawVerticalLine ((int) x, (float) area.getY(), (float) area.getBottom());
    }

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawHorizontalLine ((int) yForDb (0.0), (float) area.getX(), (float) area.getRight());

    juce::Path curve;
    const auto width = juce::jmax (1, area.getWidth());

    for (int pixel = 0; pixel < width; ++pixel)
    {
        const auto normalised = (double) pixel / (double) (width - 1);
        const auto hz = minHz * std::pow (maxHz / minHz, normalised);
        const auto omega = 2.0 * juce::MathConstants<double>::pi * hz / sampleRate;

        const auto magnitude = magnitudeAt (highCoefficients, omega)
                               * magnitudeAt (lowCoefficients, omega);
        const auto db = juce::Decibels::gainToDecibels (magnitude, minDb);
        const auto clamped = juce::jlimit (minDb, maxDb, db);

        const auto x = (float) (area.getX() + pixel);
        const auto y = yForDb (clamped);

        if (pixel == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));
}
