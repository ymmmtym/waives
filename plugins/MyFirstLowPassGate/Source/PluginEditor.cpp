#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241f1a };
    const juce::Colour backgroundBottom { 0xff100d0a };
    const juce::Colour accent           { 0xffe8b45f };
    const juce::Colour accentDim        { 0xff6b5433 };
    const juce::Colour textPrimary      { 0xfff7efe3 };
    const juce::Colour textSecondary    { 0xffa89a88 };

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
        { ParamIDs::cutoff,      "CUTOFF",      "Cutoff",      "Corner the gate closes to between hits." },
        { ParamIDs::depth,       "DEPTH",       "Depth",       "How far the opto voltage opens the corner." },
        { ParamIDs::attack,      "ATTACK",      "Attack",      "How fast the opto reacts to light." },
        { ParamIDs::decay,       "DECAY",       "Decay",       "How slowly the opto forgets it." },
        { ParamIDs::sensitivity, "SENSITIVITY", "Sensitivity", "Input gain into the detector." },
        { ParamIDs::resonance,   "RESONANCE",   "Resonance",   "Colour at the corner, plus drive into the filter." },
        { ParamIDs::mix,         "MIX",         "Mix",         "Blend between dry input and the gate." },
        { ParamIDs::output,      "OUTPUT",      "Output",      "Output gain after the mix." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    constexpr int meterHeight = 10;
}

MyFirstLowPassGateAudioProcessorEditor::MyFirstLowPassGateAudioProcessorEditor (
    MyFirstLowPassGateAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 380, 1100, 760);

    titleLabel.setText ("MyFirstLowPassGate", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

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
        knob.slider.setDoubleClickReturnValue (true, 0.0);
        knob.slider.onValueChange = [this, index, &knob]
        {
            if (auto* parameter = apvts.getParameter (knobSpecs[index].parameterID))
                knob.slider.setDoubleClickReturnValue (
                    true, parameter->convertFrom0to1 (parameter->getDefaultValue()));
        };

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        attachments[index] = std::make_unique<SliderAttachment> (
            apvts, spec.parameterID, knob.slider);
    }

    styleKnobLabel (modeLabel, "MODE");
    addAndMakeVisible (modeLabel);

    modeBox.setComponentID ("modeBox");
    modeBox.setTitle ("Mode");
    modeBox.setTooltip ("Both couples level and corner, VCA gates level only, Filter sweeps the corner only.");
    addAndMakeVisible (modeBox);

    bypassButton.setComponentID ("bypassButton");
    addAndMakeVisible (bypassButton);

    modeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::mode, modeBox);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (24);

    setSize (720, 420);
}

MyFirstLowPassGateAudioProcessorEditor::~MyFirstLowPassGateAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLowPassGateAudioProcessorEditor::timerCallback()
{
    refreshStatus();
    repaint();
}

void MyFirstLowPassGateAudioProcessorEditor::refreshStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        statusLabel.setText ("not prepared yet", juce::dontSendNotification);
        return;
    }

    const auto hertz = juce::jlimit (20.0f, 8000.0f,
                                     apvts.getRawParameterValue (ParamIDs::cutoff)->load());

    statusLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  base "
                             + juce::String (hertz, 0) + " Hz  |  env "
                             + juce::String (processorRef.getEnvelope() * 100.0f, 0) + " %",
                         juce::dontSendNotification);
}

//==============================================================================
void MyFirstLowPassGateAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    // Opto voltage meter: the same control the audio thread uses, drawn so the
    // coupling between level and corner is visible.
    const auto envelope = juce::jlimit (0.0f, 1.0f, processorRef.getEnvelope());
    displayedEnvelope += (envelope - displayedEnvelope) * 0.35f;

    const auto area = getLocalBounds().reduced (16).removeFromBottom (meterHeight).toFloat();

    g.setColour (accentDim);
    g.fillRoundedRectangle (area, 4.0f);

    if (displayedEnvelope > 0.001f)
    {
        g.setColour (accent);
        g.fillRoundedRectangle (area.withWidth (juce::jmax (4.0f, area.getWidth() * displayedEnvelope)),
                                4.0f);
    }
}

void MyFirstLowPassGateAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (34);
    titleLabel.setBounds (header.removeFromLeft (260));
    statusLabel.setBounds (header);

    area.removeFromTop (6);
    auto footer = area.removeFromBottom (meterHeight + 12);
    footer.removeFromTop (12);
    area.removeFromBottom (10);

    auto controls = area.removeFromTop (juce::jmin (area.getHeight(), 120));
    modeLabel.setBounds (controls.removeFromLeft (60).withTrimmedTop (4));
    modeBox.setBounds (controls.removeFromLeft (150).withTrimmedTop (4).withHeight (24));
    controls.removeFromLeft (20);
    bypassButton.setBounds (controls.removeFromLeft (110).withTrimmedTop (4));

    auto grid = area;
    const auto knobWidth = grid.getWidth() / 4;

    for (int row = 0; row < 2; ++row)
    {
        auto line = grid.removeFromTop (juce::jmax (1, grid.getHeight() / (2 - row)));

        for (int column = 0; column < 4; ++column)
        {
            auto slot = line.removeFromLeft (column == 3 ? line.getWidth() : knobWidth);
            auto& knob = knobs[(size_t) (row * 4 + column)];

            knob.label.setBounds (slot.removeFromTop (16));
            slot.reduce (6, 0);
            knob.slider.setBounds (slot);
        }
    }
}
