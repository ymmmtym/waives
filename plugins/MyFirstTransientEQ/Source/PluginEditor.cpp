#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2a2e };
    const juce::Colour backgroundBottom { 0xff0c1114 };
    const juce::Colour accent           { 0xff3ec7a5 };
    const juce::Colour accentDim        { 0xff1d5c4c };
    const juce::Colour textPrimary      { 0xffeef5f3 };
    const juce::Colour textSecondary    { 0xff8fa3a0 };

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 18);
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
        { ParamIDs::transient, "TRANSIENT", "Transient",
          "Gain applied to the attack of the sound." },
        { ParamIDs::tonal,     "TONAL",     "Tonal",
          "Gain applied to the steady part of the sound." },
        { ParamIDs::split,     "SPLIT",     "Split",
          "How slow the detector must be before content counts as tonal." },
        { ParamIDs::output,    "OUTPUT",    "Output",
          "Output trim." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "Blend between the dry input and the processed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (56).reduced (8, 6);
    }
}

MyFirstTransientEQAudioProcessorEditor::MyFirstTransientEQAudioProcessorEditor (
        MyFirstTransientEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 320, 1100, 620);

    titleLabel.setText ("MyFirstTransientEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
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
    setSize (620, 320);
    startTimerHz (10);
}

MyFirstTransientEQAudioProcessorEditor::~MyFirstTransientEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTransientEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    drawSplit (g, meterArea (getLocalBounds()));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstTransientEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (56 + 8);

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstTransientEQAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstTransientEQAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstTransientEQAudioProcessorEditor::drawSplit (juce::Graphics& g,
                                                       juce::Rectangle<int> area) const
{
    const auto amount = juce::jlimit (0.0f, 1.0f, processorRef.getTransientAmount());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    auto bar = area.reduced (2).toFloat();
    auto tonalPart = bar.withWidth (bar.getWidth() * (1.0f - amount));
    auto transientPart = bar.withTrimmedLeft (tonalPart.getWidth());

    g.setColour (accentDim.withAlpha (0.55f));
    g.fillRect (tonalPart);

    g.setColour (accent);
    g.fillRect (transientPart);

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("TONAL", area.reduced (6, 0), juce::Justification::centredLeft);
    g.drawText ("TRANSIENT", area.reduced (6, 0), juce::Justification::centredRight);
}
