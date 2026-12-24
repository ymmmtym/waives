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
        { ParamIDs::lowCrossover,  "LOW XOVER",  "Low Crossover",  "Boundary between the low and mid bands." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High Crossover", "Boundary between the mid and high bands." },
        { ParamIDs::threshold,     "THRESHOLD",  "Threshold",      "Bands below this level are pushed down." },
        { ParamIDs::ratio,         "RATIO",      "Ratio",          "How strongly quiet material is pushed down. 1:1 is off." },
        { ParamIDs::range,         "RANGE",      "Range",          "Maximum attenuation the expander may apply." },
        { ParamIDs::attack,        "ATTACK",     "Attack",         "How quickly expansion reacts when the level rises." },
        { ParamIDs::release,       "RELEASE",    "Release",        "How quickly expansion returns after a loud passage." },
        { ParamIDs::mix,           "MIX",        "Mix",            "Blend between dry input and expanded signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMultibandExpanderAudioProcessorEditor::MyFirstMultibandExpanderAudioProcessorEditor (
        MyFirstMultibandExpanderAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 420, 1200, 800);

    titleLabel.setText ("MyFirstMultibandExpander", juce::dontSendNotification);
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
    infoLabel.setText ("LOW / MID / HIGH band gain reduction", juce::dontSendNotification);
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
    setSize (720, 420);
    startTimerHz (4);
}

MyFirstMultibandExpanderAudioProcessorEditor::~MyFirstMultibandExpanderAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandExpanderAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 58, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandExpanderAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (42);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    const auto rows = 2;
    const auto columns = (int) knobs.size() / rows;
    const auto rowHeight = area.getHeight() / rows;
    const auto columnWidth = area.getWidth() / columns;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto row = (int) index / columns;
        const auto column = (int) index % columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * columnWidth,
                                          area.getY() + row * rowHeight,
                                          columnWidth, rowHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultibandExpanderAudioProcessorEditor::timerCallback()
{
    updateStatusLabel();
}

void MyFirstMultibandExpanderAudioProcessorEditor::updateStatusLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        statusLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    statusLabel.setText ("low " + juce::String (processorRef.getBandGainDb (0), 1) + " dB"
                             + "  |  mid " + juce::String (processorRef.getBandGainDb (1), 1) + " dB"
                             + "  |  high " + juce::String (processorRef.getBandGainDb (2), 1) + " dB"
                             + "  |  " + juce::String (sampleRate / 1000.0, 1) + " kHz",
                         juce::dontSendNotification);
}
