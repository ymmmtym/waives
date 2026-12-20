#include "PluginEditor.h"
#include <cmath>
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1a2634 };
    const juce::Colour backgroundBottom { 0xff0b1118 };
    const juce::Colour accent           { 0xff5fc8e8 };
    const juce::Colour accentDim        { 0xff2f6076 };
    const juce::Colour meterFill        { 0xffe8b45f };
    const juce::Colour textPrimary      { 0xffe9f3f7 };
    const juce::Colour textSecondary    { 0xff8fa3ae };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold",     "Level where compression starts." },
        { ParamIDs::ratio,     "RATIO",     "Ratio",         "How hard signals above the threshold are reduced." },
        { ParamIDs::attack,    "ATTACK",    "Attack",        "How quickly the gain reduction reacts." },
        { ParamIDs::release,   "RELEASE",   "Release",       "How quickly the gain returns after a peak." },
        { ParamIDs::knee,      "KNEE",      "Knee",          "Width of the soft transition around the threshold." },
        { ParamIDs::sidechain, "SC HPF",    "Sidechain HPF", "High-pass on the detector to ignore low frequencies." },
        { ParamIDs::makeup,    "MAKEUP",    "Makeup",        "Gain applied after compression." },
        { ParamIDs::mix,       "MIX",       "Mix",           "Blend between dry input and compressed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");
}

MyFirstCompressorAudioProcessorEditor::MyFirstCompressorAudioProcessorEditor (MyFirstCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (600, 380, 1100, 700);

    titleLabel.setText ("MyFirstCompressor", juce::dontSendNotification);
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
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (20);

    setSize (640, 440);
}

MyFirstCompressorAudioProcessorEditor::~MyFirstCompressorAudioProcessorEditor()
{
    stopTimer();
}

void MyFirstCompressorAudioProcessorEditor::timerCallback()
{
    refreshStatus();

    const auto reduction = processorRef.getGainReductionDb();

    if (std::abs (reduction - meterReductionDb) > 0.05f)
    {
        meterReductionDb = reduction;
        repaint();
    }
}

void MyFirstCompressorAudioProcessorEditor::refreshStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto status = sampleRate > 0.0
                            ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                  + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                            : juce::String ("not prepared");

    if (statusLabel.getText() != status)
        statusLabel.setText (status, juce::dontSendNotification);
}

//==============================================================================
void MyFirstCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 70, 16.0f, (float) getWidth() - 16.0f);

    // Gain-reduction meter: 0 dB on the left, 24 dB of reduction on the right.
    auto footer = getLocalBounds().reduced (16).removeFromBottom (54);
    auto meter = footer.withTrimmedRight (120).withSizeKeepingCentre (footer.getWidth() - 120, 18);

    g.setColour (textSecondary.withAlpha (0.25f));
    g.fillRoundedRectangle (meter.toFloat(), 4.0f);

    const auto proportion = juce::jlimit (0.0f, 1.0f, meterReductionDb / 24.0f);

    if (proportion > 0.0f)
    {
        g.setColour (meterFill);
        g.fillRoundedRectangle (meter.withWidth ((int) (meter.getWidth() * proportion)).toFloat(), 4.0f);
    }

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.drawText ("GR  -" + juce::String (meterReductionDb, 1) + " dB",
                footer.withTrimmedRight (120), juce::Justification::centredLeft);
}

void MyFirstCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (54);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    constexpr int columns = 4;
    constexpr int rows = 2;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}
