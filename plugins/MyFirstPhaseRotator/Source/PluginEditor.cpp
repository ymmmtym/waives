#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace
{
    const juce::Colour backgroundTop    { 0xff221f33 };
    const juce::Colour backgroundBottom { 0xff0d0b12 };
    const juce::Colour accent           { 0xff8b7bf7 };
    const juce::Colour accentDim        { 0xff3b3560 };
    const juce::Colour textPrimary      { 0xfff1eefb };
    const juce::Colour textSecondary    { 0xff9c96b8 };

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
        { ParamIDs::frequency, "FREQUENCY", "Frequency", "Corner where the all-pass rotates by 180 degrees." },
        { ParamIDs::blend,     "BLEND",     "Blend",     "Dry-to-rotated crossfade. 100 % is pure all-pass." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 2,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (180).reduced (8);
    }

    // Phase of the all-pass in radians at one frequency.
    double phaseRadians (const waives::dsp::Coefficients& c, double frequency, double rate)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / rate;

        const std::complex<double> z1 (std::cos (-omega), std::sin (-omega));
        const auto z2 = z1 * z1;

        const auto numerator = (double) c[0] + (double) c[1] * z1 + (double) c[2] * z2;
        const auto denominator = 1.0 + (double) c[3] * z1 + (double) c[4] * z2;

        return std::arg (numerator / denominator);
    }
}

MyFirstPhaseRotatorAudioProcessorEditor::MyFirstPhaseRotatorAudioProcessorEditor (
        MyFirstPhaseRotatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (480, 430, 900, 720);

    titleLabel.setText ("MyFirstPhaseRotator", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, textSecondary);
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
    setSize (480, 430);
    startTimerHz (10);
}

MyFirstPhaseRotatorAudioProcessorEditor::~MyFirstPhaseRotatorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstPhaseRotatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto response = responseArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (response.toFloat(), 4.0f, 1.0f);

    g.setColour (textSecondary.withAlpha (0.18f));
    g.drawHorizontalLine (response.getCentreY(), (float) response.getX(),
                          (float) response.getRight());

    drawResponse (g, response.reduced (8));

    auto axis = response.reduced (8);
    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("0 dB / 0 deg", axis.removeFromTop (14), juce::Justification::topLeft);
    g.drawText ("-360 deg", axis.removeFromBottom (14), juce::Justification::bottomLeft);
    g.drawText ("20 Hz", axis, juce::Justification::bottomLeft);
    g.drawText ("20 kHz", axis, juce::Justification::bottomRight);

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstPhaseRotatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (180 + 8);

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
void MyFirstPhaseRotatorAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstPhaseRotatorAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstPhaseRotatorAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto sampleRate = processorRef.getCurrentSampleRate() > 0.0
                                ? processorRef.getCurrentSampleRate()
                                : 48000.0;

    const auto frequency = processorRef.getValueTreeState()
                               .getRawParameterValue (ParamIDs::frequency)
                               ->load();
    const auto coefficients = waives::dsp::allPass (
        sampleRate, frequency, MyFirstPhaseRotatorAudioProcessor::rotationQ);

    const auto yFor = [&area] (double radians)
    {
        const auto normalised = std::clamp (-radians / (2.0 * juce::MathConstants<double>::pi),
                                            0.0, 1.0);
        return (float) area.getY() + (float) normalised * (float) area.getHeight();
    };

    juce::Path curve;
    auto started = false;
    auto previousRadians = 0.0;
    auto unwrapped = 0.0;

    for (int x = area.getX(); x <= area.getRight(); ++x)
    {
        const auto normalised = (double) (x - area.getX()) / (double) juce::jmax (1, area.getWidth());
        const auto hertz = 20.0 * std::pow (1000.0, normalised);

        const auto radians = phaseRadians (coefficients, hertz, sampleRate);

        // std::arg wraps at +/-pi; keep the plotted curve monotonic.
        if (started)
        {
            const auto delta = radians - previousRadians;

            if (delta < -juce::MathConstants<double>::pi)
                unwrapped -= 2.0 * juce::MathConstants<double>::pi;
            else if (delta > juce::MathConstants<double>::pi)
                unwrapped += 2.0 * juce::MathConstants<double>::pi;
        }

        previousRadians = radians;
        const auto degrees = unwrapped + radians;

        if (! started)
        {
            curve.startNewSubPath ((float) x, yFor (degrees));
            started = true;
        }
        else
        {
            curve.lineTo ((float) x, yFor (degrees));
        }
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));
}
