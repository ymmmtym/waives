#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2b2a };
    const juce::Colour backgroundBottom { 0xff0d1212 };
    const juce::Colour accent           { 0xff5fd0a8 };
    const juce::Colour accentDim        { 0xff2f6654 };
    const juce::Colour textPrimary      { 0xfff0f5f3 };
    const juce::Colour textSecondary    { 0xff8fa39d };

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
        { ParamIDs::frequency,   "FREQUENCY",   "Frequency",   "Resting corner of the band-pass before the envelope sweeps it." },
        { ParamIDs::range,       "RANGE",       "Range",       "How far the envelope sweeps the corner upward, in octaves." },
        { ParamIDs::resonance,   "RESONANCE",   "Resonance",   "Sharpness of the band-pass peak." },
        { ParamIDs::sensitivity, "SENSITIVITY", "Sensitivity", "Gain applied to the detector, so quiet sources still sweep." },
        { ParamIDs::attack,      "ATTACK",      "Attack",      "How quickly the envelope follows a rising level." },
        { ParamIDs::release,     "RELEASE",     "Release",     "How quickly the envelope falls back after the peak." },
        { ParamIDs::mix,         "MIX",         "Mix",         "Dry to wet balance." },
        { ParamIDs::output,      "OUTPUT",      "Output",      "Level trim on the wah path only." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");
}

MyFirstAutoWahAudioProcessorEditor::MyFirstAutoWahAudioProcessorEditor (
        MyFirstAutoWahAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (760, 440, 1280, 820);

    titleLabel.setText ("MyFirstAutoWah", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    statusLabel.setColour (juce::Label::textColourId, accent);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.8f));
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
    setSize (760, 440);
    startTimerHz (30);
}

MyFirstAutoWahAudioProcessorEditor::~MyFirstAutoWahAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoWahAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 72, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoWahAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (56);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    infoLabel.setBounds (footer.removeFromLeft (footer.getWidth() - 8));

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
void MyFirstAutoWahAudioProcessorEditor::timerCallback()
{
    updateStatusLabel();
}

void MyFirstAutoWahAudioProcessorEditor::updateStatusLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto cutoff = processorRef.getCurrentCutoffHz();

    statusLabel.setText (cutoff > 0.0f
                             ? "CUTOFF  " + juce::String (cutoff, 0) + " Hz"
                             : "CUTOFF  --",
                         juce::dontSendNotification);

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
