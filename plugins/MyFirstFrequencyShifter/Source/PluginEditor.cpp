#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff152a2b };
    const juce::Colour backgroundBottom { 0xff0b1617 };
    const juce::Colour accent           { 0xff5fd6c4 };
    const juce::Colour accentDim        { 0xff3a7d74 };
    const juce::Colour textPrimary      { 0xffe9f7f5 };
    const juce::Colour textSecondary    { 0xff8fa8a5 };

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
        { ParamIDs::shift,  "SHIFT",  "Shift",  "Hertz added to every partial in the left channel." },
        { ParamIDs::offset, "OFFSET", "Offset", "Extra shift for the right channel, for a wide detune." },
        { ParamIDs::mix,    "MIX",    "Mix",    "Blend between the dry input and the shifted signal." },
        { ParamIDs::output, "OUTPUT", "Output", "Gain applied after shifting." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    void drawArrow (juce::Graphics& g, float fromX, float toX, float y, float alpha)
    {
        g.setColour (accent.withAlpha (alpha));
        g.drawLine (fromX, y, toX, y, 1.0f);

        const auto direction = toX >= fromX ? 1.0f : -1.0f;

        juce::Path head;
        head.addTriangle (toX, y,
                          toX - direction * 5.0f, y - 3.0f,
                          toX - direction * 5.0f, y + 3.0f);
        g.fillPath (head);
    }

    juce::Rectangle<int> scopeArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        area.removeFromTop (52);
        area.removeFromBottom (126);
        return area;
    }
}

MyFirstFrequencyShifterAudioProcessorEditor::MyFirstFrequencyShifterAudioProcessorEditor (
        MyFirstFrequencyShifterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 360, 1000, 700);

    titleLabel.setText ("MyFirstFrequencyShifter", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("every partial moves by the same number of hertz", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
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
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (560, 400);
    startTimerHz (20);
}

MyFirstFrequencyShifterAudioProcessorEditor::~MyFirstFrequencyShifterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstFrequencyShifterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto scope = scopeArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (scope.toFloat(), 4.0f, 1.0f);

    drawShift (g, scope.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstFrequencyShifterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    auto footer = area.removeFromBottom (30);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    infoLabel.setBounds (footer);

    auto knobRow = area.removeFromBottom (96);
    knobRow.removeFromTop (16);   // the scope keeps the space above the knobs

    const auto cellWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (knobRow.getX() + (int) index * cellWidth,
                                          knobRow.getY(), cellWidth, knobRow.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstFrequencyShifterAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (scopeArea (getLocalBounds()));
}

void MyFirstFrequencyShifterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto shift = processorRef.getCurrentShiftHz();
    const auto latency = MyFirstFrequencyShifterAudioProcessor::latencySamples;

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (shift >= 0.0f ? "+" : "") + juce::String (shift, 0) + " Hz  |  "
                                 + juce::String (latency) + " smp latency  |  "
                                 + juce::String (sampleRate / 1000.0, 1) + " kHz"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstFrequencyShifterAudioProcessorEditor::drawShift (juce::Graphics& g,
                                                             juce::Rectangle<int> area) const
{
    if (area.getWidth() < 8 || area.getHeight() < 8)
        return;

    const auto shift = apvts.getRawParameterValue (ParamIDs::shift)->load();
    const auto offset = apvts.getRawParameterValue (ParamIDs::offset)->load();

    const auto centreY = (float) area.getCentreY();

    // A logarithmic ruler from 20 Hz to 20 kHz, so the picture reads like the
    // spectrum the shifter moves.
    const auto toX = [&area] (float hertz)
    {
        const auto position = std::log2 (juce::jlimit (20.0f, 20000.0f, hertz) / 20.0f)
                              / std::log2 (20000.0f / 20.0f);
        return (float) area.getX() + position * (float) area.getWidth();
    };

    g.setColour (textSecondary.withAlpha (0.3f));

    for (float decade = 100.0f; decade <= 10000.0f; decade *= 10.0f)
        g.drawVerticalLine ((int) toX (decade), (float) area.getY(), (float) area.getBottom());

    // Three partials: where they start (dim) and where the shifter puts them.
    constexpr std::array<float, 3> partials { 220.0f, 880.0f, 3520.0f };

    for (size_t index = 0; index < partials.size(); ++index)
    {
        const auto fromX = toX (partials[index]);
        const auto toLeftX = toX (partials[index] + shift);
        const auto toRightX = toX (partials[index] + shift + offset);
        const auto y = centreY - 18.0f + (float) index * 18.0f;

        g.setColour (accentDim.withAlpha (0.35f));
        g.drawVerticalLine ((int) fromX, y - 6.0f, y + 6.0f);

        drawArrow (g, fromX, toLeftX, y, 0.9f);

        if (std::abs (offset) > 0.5f)
            drawArrow (g, fromX, toRightX, y + 2.0f, 0.45f);
    }
}
