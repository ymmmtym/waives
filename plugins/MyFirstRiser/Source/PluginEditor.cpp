#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2430 };
    const juce::Colour backgroundBottom { 0xff0b0f14 };
    const juce::Colour accent           { 0xff3fb6c9 };
    const juce::Colour accentDim        { 0xff1f5a66 };
    const juce::Colour textPrimary      { 0xffeef4f6 };
    const juce::Colour textSecondary    { 0xff8fa2ab };

    constexpr double displayMinHz = 20.0;
    constexpr double displayMaxHz = 20000.0;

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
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
        { ParamIDs::rate,           "RATE",     "Rate",      "How often the sweep repeats." },
        { ParamIDs::startFrequency, "START",    "Start",     "Lowest frequency of the sweep." },
        { ParamIDs::endFrequency,   "END",      "End",       "Highest frequency of the sweep." },
        { ParamIDs::resonance,      "RESONANCE", "Resonance", "Q of the sweeping band pass." },
        { ParamIDs::shape,          "SHAPE",    "Shape",     "Low: the sweep lingers low. High: it jumps up early." },
        { ParamIDs::width,          "WIDTH",    "Width",     "Stereo spread of the generated signal." },
        { ParamIDs::level,          "LEVEL",    "Level",     "Output level of the generator." },
        { ParamIDs::mix,            "MIX",      "Mix",       "Input versus generated sweep." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> sweepArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (132).reduced (8);
    }

    float frequencyToY (double hertz, juce::Rectangle<int> area)
    {
        const auto position = (std::log (juce::jlimit (displayMinHz, displayMaxHz, hertz))
                               - std::log (displayMinHz))
                              / (std::log (displayMaxHz) - std::log (displayMinHz));

        return (float) area.getBottom() - (float) position * (float) area.getHeight();
    }
}

MyFirstRiserAudioProcessorEditor::MyFirstRiserAudioProcessorEditor (
        MyFirstRiserAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (600, 420, 1100, 800);

    titleLabel.setText ("MyFirstRiser", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, textSecondary);
    infoLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (infoLabel);

    sourceBox.setComponentID (juce::String (ParamIDs::source) + "Box");
    sourceBox.setTitle ("Source");
    sourceBox.setDescription ("Noise, a tone at the sweep frequency, or both.");
    sourceBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    sourceBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    sourceBox.setColour (juce::ComboBox::textColourId, textPrimary);
    sourceBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (sourceBox);
    sourceAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::source, sourceBox);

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
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    bypassButton.setComponentID ("bypassButton");
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (600, 420);
    startTimerHz (30);
}

MyFirstRiserAudioProcessorEditor::~MyFirstRiserAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstRiserAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = sweepArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawSweep (g, area.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstRiserAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (40);
    titleLabel.setBounds (header.removeFromLeft (header.getWidth() / 2));
    infoLabel.setBounds (header);

    area.removeFromTop (132 + 4);

    auto sourceRow = area.removeFromTop (30);
    sourceBox.setBounds (sourceRow.removeFromLeft (140).withSizeKeepingCentre (140, 26));

    auto footer = area.removeFromBottom (32);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    // Two rows of four knobs.
    const auto rowHeight = area.getHeight() / 2;
    const auto cellWidth = area.getWidth() / 4;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto row = (int) index / 4;
        const auto column = (int) index % 4;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * rowHeight,
                                          cellWidth, rowHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstRiserAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (sweepArea (getLocalBounds()));
}

void MyFirstRiserAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto cutoff = processorRef.getCurrentCutoffHz();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (cutoff, 0) + " Hz  |  "
                                 + juce::String (sampleRate / 1000.0, 1) + " kHz"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstRiserAudioProcessorEditor::drawSweep (juce::Graphics& g,
                                                  juce::Rectangle<int> area) const
{
    const auto startHz = (double) knobs[1].slider.getValue();
    const auto endHz = (double) knobs[2].slider.getValue();
    const auto shape = juce::jlimit (0.0, 1.0, knobs[4].slider.getValue() * 0.01);
    const auto exponent = std::pow (4.0, 2.0 * shape - 1.0);

    juce::Path curve;

    for (int x = 0; x <= area.getWidth(); x += 2)
    {
        const auto phase = (double) x / (double) juce::jmax (1, area.getWidth());
        const auto frequency = startHz * std::pow (endHz / startHz, std::pow (phase, exponent));
        const auto y = frequencyToY (frequency, area);

        if (x == 0)
            curve.startNewSubPath ((float) area.getX(), y);
        else
            curve.lineTo ((float) (area.getX() + x), y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    // A dot rides the curve so the sweep reads at a glance.
    const auto phase = juce::jlimit (0.0, 1.0, (double) processorRef.getSweepPhase());
    const auto frequency = startHz * std::pow (endHz / startHz, std::pow (phase, exponent));
    const auto dotX = (float) (area.getX() + phase * (double) area.getWidth());
    const auto dotY = frequencyToY (frequency, area);

    g.setColour (textPrimary);
    g.fillEllipse (dotX - 4.0f, dotY - 4.0f, 8.0f, 8.0f);

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", area.removeFromBottom (14), juce::Justification::bottomLeft);
}
