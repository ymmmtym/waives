#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2230 };
    const juce::Colour backgroundBottom { 0xff0d1119 };
    const juce::Colour accent           { 0xff5bc0be };
    const juce::Colour accentDim        { 0xff2f6f6d };
    const juce::Colour textPrimary      { 0xffe8eef4 };
    const juce::Colour textSecondary    { 0xff8b97a6 };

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
        { ParamIDs::attack,  "ATTACK",  "Attack",  "How much the leading edge of each note is boosted. Negative softens it." },
        { ParamIDs::sustain, "SUSTAIN", "Sustain", "Positive lifts the body of a note; negative shortens the tail." },
        { ParamIDs::mix,     "MIX",     "Mix",     "Blend with the untouched input. 100 % is the shaped signal alone." },
        { ParamIDs::output,  "OUTPUT",  "Output",  "Output trim, after the shaping stage." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (16);
    }
}

MyFirstTransientShaperAudioProcessorEditor::MyFirstTransientShaperAudioProcessorEditor (
        MyFirstTransientShaperAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);

    titleLabel.setText ("MyFirstTransientShaper", juce::dontSendNotification);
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

    presetButton.setTooltip ("Factory presets. Picking the current one again reloads it.");
    presetButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    presetButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    presetButton.onClick = [this]
    {
        juce::PopupMenu menu;

        for (int program = 0; program < processorRef.getNumPrograms(); ++program)
            menu.addItem (program + 1, processorRef.getProgramName (program), true,
                          program == processorRef.getCurrentProgram());

        // The menu outlives this call and the host may destroy the editor while
        // it is open, so hold a safe pointer rather than `this`.
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton),
                            [safe = juce::Component::SafePointer<MyFirstTransientShaperAudioProcessorEditor> (this)] (int result)
                            {
                                if (result > 0 && safe != nullptr)
                                    safe->processorRef.applyFactoryPreset (result - 1);
                            });
    };
    addAndMakeVisible (presetButton);

    bypassButton.setButtonText ("BYPASS");
    bypassButton.setColour (juce::ToggleButton::textColourId, textSecondary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    bypassButton.setColour (juce::ToggleButton::tickDisabledColourId, textSecondary);
    bypassButton.setTooltip ("Pass the audio through untouched, for an A/B comparison");
    bypassButton.setTitle ("Bypass");
    addAndMakeVisible (bypassButton);

    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (480, 360);
    setResizeLimits (480, 360, 900, 620);

    updateInfoLabel();
    startTimerHz (15);
}

MyFirstTransientShaperAudioProcessorEditor::~MyFirstTransientShaperAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTransientShaperAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();

    presetButton.setButtonText (processorRef.getProgramName (processorRef.getCurrentProgram()));

    bool needsRepaint = false;

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto peak = processorRef.getMeterLevel (channel);
        const auto decayed = juce::jmax (peak, meterDisplay[(size_t) channel] * 0.86f);

        if (std::abs (decayed - meterDisplay[(size_t) channel]) > 1.0e-4f)
            needsRepaint = true;

        meterDisplay[(size_t) channel] = decayed;
    }

    if (needsRepaint)
        repaint();
}

void MyFirstTransientShaperAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("waiting for audio device", juce::dontSendNotification);
        statusLabel.setText ("TRANSIENT - attack / sustain", juce::dontSendNotification);
        return;
    }

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz   "
                           + juce::String (processorRef.getActiveChannelCount()) + " ch   "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples",
                       juce::dontSendNotification);

    const auto attack  = apvts.getRawParameterValue (ParamIDs::attack)->load();
    const auto sustain = apvts.getRawParameterValue (ParamIDs::sustain)->load();

    statusLabel.setText ("TRANSIENT - attack " + juce::String (attack, 0) + " %, sustain "
                             + juce::String (sustain, 0) + " %",
                         juce::dontSendNotification);
}

//==============================================================================
void MyFirstTransientShaperAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

    g.setColour (accent.withAlpha (0.85f));
    g.fillRoundedRectangle (16.0f, 50.0f, 48.0f, 2.5f, 1.25f);

    drawMeter (g, meterArea (getLocalBounds()));

    g.setColour (textSecondary.withAlpha (0.3f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void MyFirstTransientShaperAudioProcessorEditor::drawMeter (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    if (area.isEmpty())
        return;

    const auto barHeight = 6;
    const auto gap = 4;

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto row = area.withHeight (barHeight).translated (0, channel * (barHeight + gap));
        const auto level = juce::jlimit (0.0f, 1.0f, meterDisplay[(size_t) channel]);

        g.setColour (textSecondary.withAlpha (0.25f));
        g.fillRoundedRectangle (row.toFloat(), 3.0f);

        g.setColour (level > 0.98f ? juce::Colours::orange : accent);
        g.fillRoundedRectangle (row.toFloat().withWidth (row.toFloat().getWidth() * level), 3.0f);
    }
}

//==============================================================================
void MyFirstTransientShaperAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    area.removeFromTop (24);
    titleLabel.setBounds (area.removeFromTop (30));
    statusLabel.setBounds (area.removeFromTop (18));
    infoLabel.setBounds (area.removeFromTop (18));

    auto controlsRow = area.removeFromTop (24);
    presetButton.setBounds (controlsRow.removeFromLeft (140));
    controlsRow.removeFromLeft (12);
    bypassButton.setBounds (controlsRow.removeFromLeft (90));

    area.removeFromTop (12);

    auto meter = meterArea (getLocalBounds());
    area.removeFromBottom (meter.getHeight() + 12);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (auto& knob : knobs)
    {
        auto column = area.removeFromLeft (knobWidth);

        knob.label.setBounds (column.removeFromTop (18));

        // Leave the text box room at the bottom of the slider.
        knob.slider.setBounds (column.reduced (6, 2));
    }
}
