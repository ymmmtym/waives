#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2431 };
    const juce::Colour backgroundBottom { 0xff0d1219 };
    const juce::Colour accent           { 0xff6aa9ff };
    const juce::Colour accentDim        { 0xff35547a };
    const juce::Colour textPrimary      { 0xffe8eef7 };
    const juce::Colour textSecondary    { 0xff8c9aac };

    constexpr float meterRangeDb = 24.0f;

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
        { ParamIDs::lowCrossover,  "LOW XOVER",  "Low Crossover",  "Split between the low band and the mid band." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High Crossover", "Split between the mid band and the high band." },
        { ParamIDs::threshold,     "THRESHOLD",  "Threshold",      "Quiet material below this level is lifted towards it, per band." },
        { ParamIDs::ratio,         "RATIO",      "Ratio",          "How strongly quiet material is lifted. 1:1 is off." },
        { ParamIDs::attack,        "ATTACK",     "Attack",         "How quickly the lift reacts when the level rises." },
        { ParamIDs::release,       "RELEASE",    "Release",        "How quickly the lift returns after a loud passage." },
        { ParamIDs::output,        "OUTPUT",     "Output",         "Output gain after upward compression." },
        { ParamIDs::mix,           "MIX",        "Mix",            "Blend between dry input and compressed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMultibandUpwardCompressorAudioProcessorEditor::MyFirstMultibandUpwardCompressorAudioProcessorEditor (
        MyFirstMultibandUpwardCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 360, 1200, 720);

    titleLabel.setText ("MyFirstMultibandUpwardCompressor", juce::dontSendNotification);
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

    updateStatusLabel();
    setSize (720, 400);
    startTimerHz (10);
}

MyFirstMultibandUpwardCompressorAudioProcessorEditor::~MyFirstMultibandUpwardCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandUpwardCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (52);
    area.removeFromBottom (42);

    drawBandMeters (g, area.removeFromBottom (52));
}

void MyFirstMultibandUpwardCompressorAudioProcessorEditor::drawBandMeters (juce::Graphics& g,
                                                                           juce::Rectangle<int> area) const
{
    static const char* const names[] = { "LOW", "MID", "HIGH" };

    const auto rowHeight = area.getHeight() / 3;

    for (int band = 0; band < 3; ++band)
    {
        auto row = juce::Rectangle<int> (area.getX(), area.getY() + band * rowHeight,
                                         area.getWidth(), rowHeight).reduced (0, 3);

        auto labelArea = row.removeFromLeft (48);

        g.setColour (textSecondary);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (names[band], labelArea, juce::Justification::centredLeft, false);

        g.setColour (accentDim.withAlpha (0.35f));
        g.fillRect (row);

        const auto boostDb = juce::jlimit (0.0f, meterRangeDb,
                                          processorRef.getCurrentBoostDb (band));
        const auto filled = (int) ((float) row.getWidth() * boostDb / meterRangeDb);

        g.setColour (accent.withAlpha (0.85f));
        g.fillRect (row.withWidth (filled));

        g.setColour (textPrimary);
        g.drawText ("+" + juce::String (boostDb, 1) + " dB", row.reduced (6, 0),
                    juce::Justification::centredRight, false);
    }
}

void MyFirstMultibandUpwardCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (42);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromBottom (52);   // band meters are painted, not laid out

    const auto rows = 2;
    const auto columns = (int) knobs.size() / rows;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto row = (int) index / columns;
        const auto column = (int) index % columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * (area.getWidth() / columns),
                                          area.getY() + row * cellHeight,
                                          area.getWidth() / columns,
                                          cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultibandUpwardCompressorAudioProcessorEditor::timerCallback()
{
    updateStatusLabel();
    repaint();
}

void MyFirstMultibandUpwardCompressorAudioProcessorEditor::updateStatusLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        statusLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    statusLabel.setText ("boost low "
                             + juce::String (processorRef.getCurrentBoostDb (0), 1) + " dB  |  mid "
                             + juce::String (processorRef.getCurrentBoostDb (1), 1) + " dB  |  high "
                             + juce::String (processorRef.getCurrentBoostDb (2), 1) + " dB  |  "
                             + juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                             + juce::String (processorRef.getCurrentBlockSize()) + " samples",
                         juce::dontSendNotification);
}
