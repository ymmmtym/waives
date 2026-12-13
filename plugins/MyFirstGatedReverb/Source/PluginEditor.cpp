#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff15212a };
    const juce::Colour backgroundBottom { 0xff080d11 };
    const juce::Colour accent           { 0xff4fc3b0 };
    const juce::Colour accentDim        { 0xff1f5a52 };
    const juce::Colour textPrimary      { 0xffe8f4f1 };
    const juce::Colour textSecondary    { 0xff93a9a4 };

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
        { ParamIDs::decay,     "DECAY",     "Decay",     "How long the reverb itself rings before the gate cuts it." },
        { ParamIDs::damping,   "DAMPING",   "Damping",   "Frequency where the tail loses its high end." },
        { ParamIDs::predelay,  "PRE-DELAY", "Pre-delay", "Gap between the dry hit and the start of the reverb." },
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Input level that opens the gate." },
        { ParamIDs::hold,      "HOLD",      "Hold",      "How long the gate stays open after the input drops." },
        { ParamIDs::release,   "RELEASE",   "Release",   "Fade time of the gate as it closes." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and gated reverb." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 7,
                   "the knob list and the attachments must stay the same length");
}

MyFirstGatedReverbAudioProcessorEditor::MyFirstGatedReverbAudioProcessorEditor (MyFirstGatedReverbAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 460, 1200, 800);

    titleLabel.setText ("MyFirstGatedReverb", juce::dontSendNotification);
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
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    gateLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    gateLabel.setColour (juce::Label::textColourId, textSecondary);
    gateLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (gateLabel);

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
    setSize (760, 500);
    startTimerHz (30);
}

MyFirstGatedReverbAudioProcessorEditor::~MyFirstGatedReverbAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstGatedReverbAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto indicator = getLocalBounds().reduced (16).removeFromBottom (28).removeFromLeft (180);
    indicator.removeFromTop (7);

    g.setColour (gateOpenDisplay ? accent : accentDim.withAlpha (0.5f));
    g.fillEllipse (indicator.removeFromLeft (14).toFloat());

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 52, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstGatedReverbAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    gateLabel.setBounds (footer.removeFromLeft (180));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Three columns; seven knobs fill three rows.
    constexpr int columns = 3;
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
void MyFirstGatedReverbAudioProcessorEditor::timerCallback()
{
    const auto open = processorRef.isGateOpen();

    if (open != gateOpenDisplay)
    {
        gateOpenDisplay = open;
        repaint();
    }

    updateInfoLabel();
}

void MyFirstGatedReverbAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    gateLabel.setText (gateOpenDisplay ? "GATE  OPEN" : "GATE  CLOSED",
                       juce::dontSendNotification);
    gateLabel.setColour (juce::Label::textColourId, gateOpenDisplay ? accent : textSecondary);
}
