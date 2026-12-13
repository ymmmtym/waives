#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2a2c };
    const juce::Colour backgroundBottom { 0xff0c1214 };
    const juce::Colour accent           { 0xff5fb3a1 };
    const juce::Colour textPrimary      { 0xfff0ece8 };
    const juce::Colour textSecondary    { 0xff9a938b };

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
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::lowAttack,     "LOW ATTACK",   "Boost (+) or cut (-) the attack of the low band." },
        { ParamIDs::lowSustain,    "LOW SUSTAIN",  "Boost (+) or cut (-) the body of the low band." },
        { ParamIDs::lowFrequency,  "LOW / MID",    "Crossover between the low and mid bands." },
        { ParamIDs::speed,         "SPEED",        "Attack time of the fast detector. Short follows clicks, long follows notes." },
        { ParamIDs::midAttack,     "MID ATTACK",   "Boost (+) or cut (-) the attack of the mid band." },
        { ParamIDs::midSustain,    "MID SUSTAIN",  "Boost (+) or cut (-) the body of the mid band." },
        { ParamIDs::highFrequency, "MID / HIGH",   "Crossover between the mid and high bands." },
        { ParamIDs::output,        "OUTPUT",       "Gain after shaping." },
        { ParamIDs::highAttack,    "HIGH ATTACK",  "Boost (+) or cut (-) the attack of the high band." },
        { ParamIDs::highSustain,   "HIGH SUSTAIN", "Boost (+) or cut (-) the body of the high band." },
        { ParamIDs::mix,           "MIX",          "Blend between the dry input and the shaped signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 11,
                   "the knob list and the attachments must stay the same length");

    constexpr int columns = 4;
}

MyFirstMultibandTransientShaperAudioProcessorEditor::MyFirstMultibandTransientShaperAudioProcessorEditor (
        MyFirstMultibandTransientShaperAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 380, 1100, 720);

    titleLabel.setText ("MyFirstMultibandTransientShaper", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("Per-band attack and sustain, split at two Linkwitz-Riley crossovers",
                           juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.label);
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

    setSize (760, 460);
}

MyFirstMultibandTransientShaperAudioProcessorEditor::~MyFirstMultibandTransientShaperAudioProcessorEditor() = default;

//==============================================================================
void MyFirstMultibandTransientShaperAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accent.withAlpha (0.6f));
    g.fillRect (0, 0, getWidth(), 2);
}

void MyFirstMultibandTransientShaperAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    titleLabel.setBounds (area.removeFromTop (28));
    subtitleLabel.setBounds (area.removeFromTop (20));
    area.removeFromTop (12);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromLeft (120).reduced (0, 4));

    const auto cellWidth  = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / 3;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row    = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        auto& knob = knobs[index];
        knob.label.setBounds (cell.removeFromTop (16));
        knob.slider.setBounds (cell);
    }
}
