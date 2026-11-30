#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff23222c };
    const juce::Colour backgroundBottom { 0xff111116 };
    const juce::Colour accent           { 0xffe0a458 };
    const juce::Colour accentDim        { 0xff6d563a };
    const juce::Colour textPrimary      { 0xfff2eeea };
    const juce::Colour textSecondary    { 0xff9a958f };

    constexpr float maximumMeterDb = 80.0f;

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
        { ParamIDs::threshold,  "THRESHOLD",  "Threshold",  "Level where the gate opens." },
        { ParamIDs::hysteresis, "HYSTERESIS", "Hysteresis", "Level drop below the threshold before the gate closes." },
        { ParamIDs::attack,     "ATTACK",     "Attack",     "How quickly the gate opens." },
        { ParamIDs::hold,       "HOLD",       "Hold",       "How long the gate stays open after the signal falls." },
        { ParamIDs::release,    "RELEASE",    "Release",    "How quickly the gate closes." },
        { ParamIDs::floorDb,    "FLOOR",      "Floor",      "Attenuation applied while the gate is closed." },
        { ParamIDs::detectHpf,  "DETECT HPF", "Detect HPF", "High-pass on the detector, so rumble does not open the gate." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 7,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (300);
    }
}

MyFirstNoiseGateAudioProcessorEditor::MyFirstNoiseGateAudioProcessorEditor (
        MyFirstNoiseGateAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 420, 1200, 800);

    titleLabel.setText ("MyFirstNoiseGate", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    attenuationLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    attenuationLabel.setColour (juce::Label::textColourId, textSecondary);
    attenuationLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (attenuationLabel);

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
    setSize (700, 420);
    startTimerHz (30);
}

MyFirstNoiseGateAudioProcessorEditor::~MyFirstNoiseGateAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstNoiseGateAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (meter.toFloat(), 4.0f, 1.0f);

    drawAttenuation (g, meter.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstNoiseGateAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto meterColumn = footer.removeFromLeft (300);
    attenuationLabel.setBounds (meterColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Two rows of four, with the seventh knob on the second row.
    constexpr int columns = 4;
    const auto rows = (int) (knobs.size() + columns - 1) / columns;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstNoiseGateAudioProcessorEditor::timerCallback()
{
    const auto attenuation = processorRef.getAttenuationDb();
    attenuationDisplay = juce::jmax (attenuation, attenuationDisplay * 0.82f);

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstNoiseGateAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    statusLabel.setText (processorRef.isGateOpen() ? "GATE OPEN" : "GATE CLOSED",
                         juce::dontSendNotification);

    attenuationLabel.setText ("ATTENUATION  -" + juce::String (attenuationDisplay, 1) + " dB",
                              juce::dontSendNotification);
}

void MyFirstNoiseGateAudioProcessorEditor::drawAttenuation (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, attenuationDisplay / maximumMeterDb);

    g.setColour (accentDim.withAlpha (0.4f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    if (proportion > 0.0f)
    {
        auto filled = area.toFloat();
        filled.setWidth (filled.getWidth() * proportion);
        g.setColour (accent);
        g.fillRoundedRectangle (filled, 3.0f);
    }
}
