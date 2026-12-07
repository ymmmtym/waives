#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241f2c };
    const juce::Colour backgroundBottom { 0xff121016 };
    const juce::Colour accent           { 0xffd29a6f };
    const juce::Colour accentDim        { 0xff6a5341 };
    const juce::Colour textPrimary      { 0xfff7f2f0 };
    const juce::Colour textSecondary    { 0xffada098 };
    const juce::Colour lampOff          { 0xff3a2a20 };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold",
          "How far above the recent peak a sample must jump to count as a click." },
        { ParamIDs::maxLength, "MAX LENGTH", "Max Length",
          "Longest damaged region that is replaced. Longer jumps are treated as attacks." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "Blend between the delayed input and the repaired signal. 0 % is a clean pass." },
    };
}

MyFirstDeclickerAudioProcessorEditor::MyFirstDeclickerAudioProcessorEditor (
        MyFirstDeclickerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 300, 900, 560);

    titleLabel.setText ("MyFirstDeclicker", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    clickLabel.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    clickLabel.setColour (juce::Label::textColourId, textSecondary);
    clickLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (clickLabel);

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

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 300);
    startTimerHz (10);
}

MyFirstDeclickerAudioProcessorEditor::~MyFirstDeclickerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstDeclickerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);

    if (! lampBounds.isEmpty())
    {
        const auto centre = lampBounds.toFloat().getCentre();
        const auto radius = (float) lampBounds.getHeight() * 0.35f;

        g.setColour (lampOff);
        g.fillEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);

        if (lampLevel > 0.01f)
        {
            g.setColour (accent.withAlpha (juce::jmin (1.0f, lampLevel)));
            g.fillEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
        }
    }
}

void MyFirstDeclickerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    lampBounds = footer.removeFromRight (28);
    clickLabel.setBounds (footer);

    auto knobRow = area;

    const auto knobWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = knobRow.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstDeclickerAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto latency = processorRef.getLatencySamples();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                                 + juce::String (latency) + " smp latency"
                           : "not prepared",
                       juce::dontSendNotification);

    const auto repaired = processorRef.getRepairedCount();

    if (repaired != lastRepairedCount)
    {
        lastRepairedCount = repaired;
        lampLevel = 1.0f;
    }
    else
    {
        lampLevel *= 0.6f;
    }

    clickLabel.setText ("clicks repaired: " + juce::String (repaired), juce::dontSendNotification);
    repaint (lampBounds.expanded (2));
}
