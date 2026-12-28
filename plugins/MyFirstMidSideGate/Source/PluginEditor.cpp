#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff20262c };
    const juce::Colour backgroundBottom { 0xff0f1216 };
    const juce::Colour accent           { 0xff58c3a8 };
    const juce::Colour accentDim        { 0xff2f5f52 };
    const juce::Colour textPrimary      { 0xffeef3f1 };
    const juce::Colour textSecondary    { 0xff96a19c };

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
        { ParamIDs::midThreshold,  "MID THRESH",   "Mid Threshold",  "Level at which the mid gate opens." },
        { ParamIDs::sideThreshold, "SIDE THRESH",  "Side Threshold", "Level at which the side gate opens." },
        { ParamIDs::hysteresis,    "HYSTERESIS",   "Hysteresis",     "Level drop below a threshold before that gate closes." },
        { ParamIDs::attack,        "ATTACK",       "Attack",         "How quickly a gate opens." },
        { ParamIDs::hold,          "HOLD",         "Hold",           "How long a gate stays open after the signal falls." },
        { ParamIDs::release,       "RELEASE",      "Release",        "How quickly a gate closes." },
        { ParamIDs::rangeDb,       "RANGE",        "Range",          "Attenuation applied while a gate is closed." },
        { ParamIDs::detectHpf,     "DETECT HPF",   "Detect HPF",     "High-pass on both detectors, so rumble cannot hold a gate open." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (52).removeFromLeft (280);
    }
}

MyFirstMidSideGateAudioProcessorEditor::MyFirstMidSideGateAudioProcessorEditor (
        MyFirstMidSideGateAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 440, 1200, 800);

    titleLabel.setText ("MyFirstMidSideGate", juce::dontSendNotification);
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
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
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

    for (auto* button : { &midGateButton, &sideGateButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (*button);
    }

    midGateAttachment  = std::make_unique<ButtonAttachment> (apvts, ParamIDs::midGate, midGateButton);
    sideGateAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::sideGate, sideGateButton);
    bypassAttachment   = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    styleKnobLabel (monitorLabel, "MONITOR");
    monitorLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (monitorLabel);

    monitorBox.addItemList ({ "Stereo", "Mid", "Side" }, 1);
    monitorBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.1f));
    monitorBox.setColour (juce::ComboBox::textColourId, textPrimary);
    monitorBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    monitorBox.setColour (juce::ComboBox::arrowColourId, textSecondary);
    addAndMakeVisible (monitorBox);
    monitorAttachment = std::make_unique<ComboAttachment> (apvts, ParamIDs::monitor, monitorBox);

    updateStatus();
    setSize (700, 440);
    startTimerHz (30);
}

MyFirstMidSideGateAudioProcessorEditor::~MyFirstMidSideGateAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMidSideGateAudioProcessorEditor::paint (juce::Graphics& g)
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
    g.drawHorizontalLine (getHeight() - 70, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMidSideGateAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (54);
    auto meterColumn = footer.removeFromLeft (280);
    attenuationLabel.setBounds (meterColumn.removeFromTop (14));

    auto controls = footer.removeFromLeft (330);
    monitorLabel.setBounds (controls.removeFromTop (14).removeFromLeft (70));
    monitorBox.setBounds (controls.removeFromTop (24).removeFromLeft (110));

    auto toggles = footer;
    midGateButton.setBounds (toggles.removeFromLeft (100).withSizeKeepingCentre (96, 24));
    sideGateButton.setBounds (toggles.removeFromLeft (100).withSizeKeepingCentre (96, 24));
    bypassButton.setBounds (toggles.removeFromRight (100).withSizeKeepingCentre (96, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Two rows of four.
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
void MyFirstMidSideGateAudioProcessorEditor::timerCallback()
{
    const auto attenuation = processorRef.getAttenuationDb();
    attenuationDisplay = juce::jmax (attenuation, attenuationDisplay * 0.82f);

    updateStatus();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstMidSideGateAudioProcessorEditor::updateStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    const auto midText  = processorRef.isMidGateOpen()  ? "MID OPEN"  : "MID CLOSED";
    const auto sideText = processorRef.isSideGateOpen() ? "SIDE OPEN" : "SIDE CLOSED";

    statusLabel.setText (juce::String (midText) + "  /  " + sideText, juce::dontSendNotification);

    attenuationLabel.setText ("ATTENUATION  -" + juce::String (attenuationDisplay, 1) + " dB",
                              juce::dontSendNotification);
}

void MyFirstMidSideGateAudioProcessorEditor::drawAttenuation (juce::Graphics& g,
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
