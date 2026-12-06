#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2733 };
    const juce::Colour backgroundBottom { 0xff0b0f14 };
    const juce::Colour accent           { 0xff4fb3c9 };
    const juce::Colour accentDim        { 0xff23525c };
    const juce::Colour textPrimary      { 0xffeef4f7 };
    const juce::Colour textSecondary    { 0xff8fa3ad };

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
        { ParamIDs::focus, "FOCUS", "Focus",     "Top of the band the sub is generated from." },
        { ParamIDs::level, "SUB",   "Sub Level", "Level of the added octave-down sub." },
        { ParamIDs::mix,   "MIX",   "Mix",       "How much of the sub is mixed into the dry signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> displayArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (140).reduced (8);
    }

    // 20 Hz .. 200 Hz mapped logarithmically onto the display width.
    float frequencyToX (float hertz, juce::Rectangle<int> area)
    {
        constexpr float lowest  = 20.0f;
        constexpr float highest = 200.0f;

        const auto position = (float) (std::log2 (juce::jlimit (lowest, highest, hertz) / lowest)
                                       / std::log2 (highest / lowest));

        return (float) area.getX() + position * (float) area.getWidth();
    }
}

MyFirstSubBassAudioProcessorEditor::MyFirstSubBassAudioProcessorEditor (
        MyFirstSubBassAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 380, 1000, 700);

    titleLabel.setText ("MyFirstSubBass", juce::dontSendNotification);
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

        juce::Component::SafePointer<MyFirstSubBassAudioProcessorEditor> safeThis (this);
        knob.slider.onValueChange = [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->repaint (displayArea (safeThis->getLocalBounds()));
        };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (560, 380);
    startTimerHz (10);
}

MyFirstSubBassAudioProcessorEditor::~MyFirstSubBassAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSubBassAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto display = displayArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (display.toFloat(), 4.0f, 1.0f);

    drawFocusBand (g, display.reduced (10));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstSubBassAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (140 + 8);

    // Three knobs in one row.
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
void MyFirstSubBassAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstSubBassAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstSubBassAudioProcessorEditor::drawFocusBand (juce::Graphics& g,
                                                        juce::Rectangle<int> area) const
{
    const auto focus = processorRef.getValueTreeState()
                           .getRawParameterValue (ParamIDs::focus)
                           ->load();
    const auto edge  = frequencyToX (focus, area);
    const auto half  = frequencyToX (focus * 0.5f, area);

    // Everything the detector passes, plus the octave the plugin adds below it.
    juce::Rectangle<float> band ((float) area.getX(), (float) area.getY(),
                                 edge - (float) area.getX(), (float) area.getHeight());
    g.setColour (accent.withAlpha (0.18f));
    g.fillRect (band);

    juce::Rectangle<float> octave (half, (float) area.getY(),
                                   edge - half, (float) area.getHeight());
    g.setColour (accent.withAlpha (0.32f));
    g.fillRect (octave);

    g.setColour (accent);
    g.drawVerticalLine ((int) edge, (float) area.getY(), (float) area.getBottom());

    const auto bottomStrip = area.removeFromBottom (14);
    const auto topStrip    = area.removeFromTop (14);

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", bottomStrip, juce::Justification::centredLeft);
    g.drawText ("200 Hz", bottomStrip, juce::Justification::centredRight);
    g.drawText ("sub = focus / 2", topStrip, juce::Justification::centred);
}
