#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff161b22 };
    const juce::Colour backgroundBottom { 0xff0b0e13 };
    const juce::Colour accent           { 0xff4aa8d8 };
    const juce::Colour accentWarm       { 0xffe0a13a };
    const juce::Colour textPrimary      { 0xffe8eef4 };
    const juce::Colour textSecondary    { 0xff8b98a6 };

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 18);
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
        { ParamIDs::threshold, "THRESH",   "Threshold", "Level where compression starts." },
        { ParamIDs::ratio,     "RATIO",    "Ratio",     "How far a signal above the threshold is pushed down." },
        { ParamIDs::attack,    "ATTACK",   "Attack",    "How quickly the gain moves down when the signal gets louder." },
        { ParamIDs::release,   "RELEASE",  "Release",   "How quickly the gain comes back up when the signal gets quieter." },
        { ParamIDs::knee,      "KNEE",     "Knee",      "Width of the soft transition around the threshold. 0 dB is a hard knee." },
        { ParamIDs::sidechain, "SIDECHAIN","Sidechain", "High-pass on the detector only. Raise it so bass does not duck the whole mix." },
        { ParamIDs::makeup,    "MAKEUP",   "Makeup",    "Gain added after compression." },
        { ParamIDs::mix,       "MIX",      "Mix",       "Blend with the uncompressed signal for parallel compression." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (18);
    }
}

MyFirstBusCompressorAudioProcessorEditor::MyFirstBusCompressorAudioProcessorEditor (
        MyFirstBusCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);

    titleLabel.setText ("MyFirstBusCompressor", juce::dontSendNotification);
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
    infoLabel.setColour (juce::Label::textColourId, textSecondary.brighter (0.3f));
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

    presetButton.setTooltip ("Factory presets. Picking the current one again reloads it.");
    presetButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    presetButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    presetButton.onClick = [this]
    {
        juce::PopupMenu menu;

        for (int program = 0; program < processorRef.getNumPrograms(); ++program)
            menu.addItem (program + 1, processorRef.getProgramName (program), true,
                          program == processorRef.getCurrentProgram());

        // A menu rather than a combo box: a combo box does not report a click on
        // the item that is already selected, so re-picking a preset after
        // turning a knob could never restore it. The menu outlives this call, so
        // it holds a safe pointer instead of `this`.
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton),
                            [safe = juce::Component::SafePointer<MyFirstBusCompressorAudioProcessorEditor> (this)] (int result)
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

    setSize (560, 420);

    // 560x420 is the size the two knob rows are designed for; below it the
    // meter and the knobs would start to overlap.
    setResizeLimits (560, 420, 1000, 700);

    updateInfoLabel();
    startTimerHz (15);
}

MyFirstBusCompressorAudioProcessorEditor::~MyFirstBusCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstBusCompressorAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();

    presetButton.setButtonText (processorRef.getProgramName (processorRef.getCurrentProgram()));

    // Meter: jump to a new peak, fall back smoothly, so a transient stays
    // readable without the bar flickering. The reduction bar is the opposite:
    // it jumps to the deepest reduction and then relaxes.
    bool needsRepaint = false;

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto peak = processorRef.getMeterLevel (channel);
        const auto decayed = juce::jmax (peak, meterDisplay[(size_t) channel] * 0.86f);

        if (std::abs (decayed - meterDisplay[(size_t) channel]) > 1.0e-4f)
            needsRepaint = true;

        meterDisplay[(size_t) channel] = decayed;
    }

    const auto reduction = processorRef.getGainReductionDb();
    const auto relaxed = juce::jmax (reduction, gainReductionDisplay - 0.6f);

    if (std::abs (relaxed - gainReductionDisplay) > 1.0e-3f)
        needsRepaint = true;

    gainReductionDisplay = relaxed;

    if (needsRepaint)
        repaint();
}

void MyFirstBusCompressorAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("waiting for audio device", juce::dontSendNotification);
        statusLabel.setText ("BUS COMPRESSOR", juce::dontSendNotification);
        return;
    }

    const auto ratio = apvts.getRawParameterValue (ParamIDs::ratio)->load();
    const auto knee = apvts.getRawParameterValue (ParamIDs::knee)->load();

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz   "
                           + juce::String (processorRef.getActiveChannelCount()) + " ch   "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples",
                       juce::dontSendNotification);

    statusLabel.setText ("GR " + juce::String (gainReductionDisplay, 1) + " dB   "
                             + juce::String (ratio, 1) + ":1   knee "
                             + juce::String (knee, 1) + " dB",
                         juce::dontSendNotification);
}

//==============================================================================
void MyFirstBusCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

    // Accent bar between the title and the status line.
    g.setColour (accent.withAlpha (0.85f));
    g.fillRoundedRectangle (16.0f, 50.0f, 48.0f, 2.5f, 1.25f);

    drawGainReduction (g, meterArea (getLocalBounds()));

    g.setColour (textSecondary.withAlpha (0.3f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void MyFirstBusCompressorAudioProcessorEditor::drawGainReduction (juce::Graphics& g,
                                                                  juce::Rectangle<int> area) const
{
    if (area.isEmpty())
        return;

    auto bar = area.withHeight (6);

    g.setColour (textSecondary.withAlpha (0.15f));
    g.fillRoundedRectangle (bar.toFloat(), 3.0f);

    // 0 dB of reduction is an empty bar, 24 dB fills it.
    const auto amount = juce::jlimit (0.0f, 1.0f, gainReductionDisplay / 24.0f);

    if (amount > 0.0f)
    {
        const auto filled = bar.withWidth (juce::roundToInt ((float) bar.getWidth() * amount));

        g.setColour (gainReductionDisplay > 12.0f ? accentWarm : accent);
        g.fillRoundedRectangle (filled.toFloat(), 3.0f);
    }
}

//==============================================================================
void MyFirstBusCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    area.removeFromBottom (18);   // the reduction meter is painted, not laid out

    titleLabel.setBounds (area.removeFromTop (34));

    area.removeFromTop (8);

    auto statusRow = area.removeFromTop (26);
    bypassButton.setBounds (statusRow.removeFromRight (92));
    statusRow.removeFromRight (8);
    presetButton.setBounds (statusRow.removeFromLeft (juce::jmin (170, statusRow.getWidth())));
    statusRow.removeFromLeft (10);
    statusLabel.setBounds (statusRow);

    area.removeFromTop (10);

    infoLabel.setBounds (area.removeFromBottom (18));
    area.removeFromBottom (10);

    // Two rows of four knobs, so the panel stays legible at the minimum size.
    constexpr int rowGap = 10;
    const auto rowHeight = (area.getHeight() - rowGap) / 2;
    const auto columns = 4;

    for (int row = 0; row < 2; ++row)
    {
        if (row > 0)
            area.removeFromTop (rowGap);

        auto rowArea = area.removeFromTop (rowHeight);

        for (int column = 0; column < columns; ++column)
        {
            auto cell = rowArea.removeFromLeft (rowArea.getWidth() / (columns - column));
            auto& knob = knobs[(size_t) (row * columns + column)];

            knob.label.setBounds (cell.removeFromTop (16));
            knob.slider.setBounds (cell.reduced (4, 0));
        }
    }
}
