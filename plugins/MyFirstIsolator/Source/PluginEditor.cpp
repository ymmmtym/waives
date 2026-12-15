#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xffe0a44a };
    const juce::Colour accentDim        { 0xff6b5a3c };
    const juce::Colour killColour       { 0xffd2584a };
    const juce::Colour textPrimary      { 0xfff0f4f7 };
    const juce::Colour textSecondary    { 0xff98a4ad };

    void styleLabel (juce::Label& label, const juce::String& text)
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

    void styleKillButton (juce::TextButton& button)
    {
        button.setClickingTogglesState (true);
        button.setColour (juce::TextButton::buttonColourId, accentDim.withAlpha (0.35f));
        button.setColour (juce::TextButton::buttonOnColourId, killColour);
        button.setColour (juce::TextButton::textColourOffId, textSecondary);
        button.setColour (juce::TextButton::textColourOnId, textPrimary);
    }

    struct BandSpec
    {
        const char* gainParameterID;
        const char* killParameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr BandSpec bandSpecs[] = {
        { ParamIDs::lowGain, ParamIDs::lowKill, "LOW", "Low band",
          "Gain for everything below the low crossover. The bottom of the range mutes the band." },
        { ParamIDs::midGain, ParamIDs::midKill, "MID", "Mid band",
          "Gain for the band between the two crossovers." },
        { ParamIDs::highGain, ParamIDs::highKill, "HIGH", "High band",
          "Gain for everything above the high crossover." },
    };

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::lowCrossover,  "LOW XOVER",  "Low crossover",
          "Where the low band ends. 24 dB/oct Linkwitz-Riley." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High crossover",
          "Where the high band starts. 24 dB/oct Linkwitz-Riley." },
        { ParamIDs::output,        "OUTPUT",     "Output",
          "Trim for the whole three-band sum." },
    };

    constexpr int margin = 16;
}

MyFirstIsolatorAudioProcessorEditor::MyFirstIsolatorAudioProcessorEditor (
        MyFirstIsolatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (600, 340, 1000, 620);

    titleLabel.setText ("MyFirstIsolator", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    hintLabel.setText ("Three bands, one knob each - kill the floor, drop the top.",
                       juce::dontSendNotification);
    hintLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    hintLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.8f));
    hintLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (hintLabel);

    for (size_t index = 0; index < bands.size(); ++index)
    {
        auto& band = bands[index];
        const auto& spec = bandSpecs[index];

        styleLabel (band.label, spec.label);
        styleRotary (band.gain);
        styleKillButton (band.kill);

        band.gain.setComponentID (juce::String (spec.gainParameterID) + "Slider");
        band.gain.setTitle (spec.title);
        band.gain.setDescription (spec.description);
        band.gain.setTooltip (spec.description);

        band.kill.setComponentID (juce::String (spec.killParameterID) + "Button");
        band.kill.setTitle (juce::String (spec.label) + " kill");
        band.kill.setTooltip ("Mute the " + juce::String (spec.label).toLowerCase() + " band.");

        if (auto* parameter = apvts.getParameter (spec.gainParameterID))
            band.gain.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (band.label);
        addAndMakeVisible (band.gain);
        addAndMakeVisible (band.kill);

        sliderAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.gainParameterID,
                                                                       band.gain);
        buttonAttachments[index] = std::make_unique<ButtonAttachment> (apvts, spec.killParameterID,
                                                                       band.kill);
    }

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        sliderAttachments[bands.size() + index]
            = std::make_unique<SliderAttachment> (apvts, spec.parameterID, knob.slider);
    }

    bypassButton.setComponentID (juce::String (ParamIDs::bypass) + "Button");
    bypassButton.setTitle ("Bypass");
    bypassButton.setTooltip ("Crossfade the whole isolator out of the path.");
    bypassButton.setColour (juce::ToggleButton::textColourId, textSecondary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);

    buttonAttachments[bands.size()]
        = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (600, 340);
}

MyFirstIsolatorAudioProcessorEditor::~MyFirstIsolatorAudioProcessorEditor() = default;

//==============================================================================
void MyFirstIsolatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(), false));
    g.fillAll();

    g.setColour (textSecondary.withAlpha (0.12f));
    g.drawHorizontalLine (juce::roundToInt (getHeight() * 0.62f), (float) margin,
                          (float) (getWidth() - margin));
}

void MyFirstIsolatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (margin);

    auto header = area.removeFromTop (34);
    titleLabel.setBounds (header.removeFromLeft (juce::jmax (160, area.getWidth() / 2)));
    hintLabel.setBounds (header);

    area.removeFromTop (6);

    auto footer = area.removeFromBottom (30);
    bypassButton.setBounds (footer.removeFromRight (100));

    auto bandArea = area.removeFromTop (juce::roundToInt (area.getHeight() * 0.58f));
    const auto bandWidth = bandArea.getWidth() / (int) bands.size();

    for (size_t index = 0; index < bands.size(); ++index)
    {
        auto column = bandArea.removeFromLeft (bandWidth).reduced (4);

        bands[index].label.setBounds (column.removeFromTop (18));
        bands[index].kill.setBounds (column.removeFromBottom (26));
        column.removeFromBottom (4);
        bands[index].gain.setBounds (column);
    }

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (auto& knob : knobs)
    {
        auto column = area.removeFromLeft (knobWidth).reduced (4);
        knob.label.setBounds (column.removeFromTop (18));
        knob.slider.setBounds (column);
    }
}
