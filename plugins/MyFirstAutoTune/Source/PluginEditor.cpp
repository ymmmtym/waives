#include "PluginEditor.h"
#include <cmath>
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xff6fb3d2 };
    const juce::Colour accentDim        { 0xff3d5a6a };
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

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::amount, "AMOUNT", "Amount",
          "How much of the way to the nearest note the pitch is moved. 0 % leaves the pitch alone." },
        { ParamIDs::retune, "RETUNE", "Retune",
          "Time the correction takes to reach the target note. Short is the hard-tune effect, long keeps a natural vibrato." },
        { ParamIDs::mix,    "MIX",    "Mix",
          "Blend between the latency-matched dry signal and the corrected one." },
        { ParamIDs::output, "OUTPUT", "Output",
          "Output trim, applied after the correction." },
    };

    struct ChoiceSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr ChoiceSpec choiceSpecs[] = {
        { ParamIDs::key,   "KEY",   "Key",
          "Tonic used when Scale is not chromatic." },
        { ParamIDs::scale, "SCALE", "Scale",
          "Chromatic snaps to the nearest semitone. Major and Minor only snap to notes in the key." },
    };
}

MyFirstAutoTuneAudioProcessorEditor::MyFirstAutoTuneAudioProcessorEditor (
        MyFirstAutoTuneAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 320, 960, 600);

    titleLabel.setText ("MyFirstAutoTune", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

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

        sliderAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                       knob.slider);
    }

    for (size_t index = 0; index < choices.size(); ++index)
    {
        auto& choice = choices[index];
        const auto& spec = choiceSpecs[index];

        styleLabel (choice.label, spec.label);

        choice.box.setComponentID (juce::String (spec.parameterID) + "Box");
        choice.box.setTitle (spec.title);
        choice.box.setDescription (spec.description);
        choice.box.setTooltip (spec.description);
        choice.box.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
        choice.box.setColour (juce::ComboBox::textColourId, textPrimary);
        choice.box.setColour (juce::ComboBox::outlineColourId, accentDim);
        choice.box.setColour (juce::ComboBox::arrowColourId, accent);

        addAndMakeVisible (choice.label);
        addAndMakeVisible (choice.box);

        if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
                apvts.getParameter (spec.parameterID)))
            choice.box.addItemList (parameter->getAllValueStrings(), 1);

        comboAttachments[index] = std::make_unique<ComboBoxAttachment> (apvts, spec.parameterID,
                                                                        choice.box);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 340);
    startTimerHz (8);
}

MyFirstAutoTuneAudioProcessorEditor::~MyFirstAutoTuneAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoTuneAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoTuneAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto knobRow = area.removeFromTop (juce::jmax (0, area.getHeight() - 96));

    const auto knobWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = knobRow.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    area.removeFromTop (8);

    const auto choiceWidth = area.getWidth() / (int) choices.size();

    for (size_t index = 0; index < choices.size(); ++index)
    {
        auto cell = area.removeFromLeft (choiceWidth).reduced (8, 0);
        choices[index].label.setBounds (cell.removeFromTop (16));
        choices[index].box.setBounds (cell.removeFromTop (28));
    }
}

//==============================================================================
void MyFirstAutoTuneAudioProcessorEditor::timerCallback()
{
    const auto frequency = processorRef.getDetectedFrequency();
    const auto cents = processorRef.getAppliedCents();
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    juce::String reading = "no note";

    if (frequency > 0.0)
    {
        const auto midi = 69.0 + 12.0 * std::log2 (frequency / 440.0);
        static const char* const names[] = { "C", "C#", "D", "D#", "E", "F",
                                             "F#", "G", "G#", "A", "A#", "B" };
        const auto nearest = (int) std::lround (midi);
        const auto noteCents = 100.0 * (midi - (double) nearest);

        reading = juce::String (names[((nearest % 12) + 12) % 12])
                    + juce::String (nearest / 12 - 1) + "  "
                    + juce::String (frequency, 1) + " Hz  "
                    + (noteCents >= 0.0 ? "+" : "") + juce::String (noteCents, 0) + " ct";
    }

    infoLabel.setText (reading + "   |   correction "
                           + (cents >= 0.0f ? "+" : "") + juce::String (cents, 0) + " ct",
                       juce::dontSendNotification);
}
