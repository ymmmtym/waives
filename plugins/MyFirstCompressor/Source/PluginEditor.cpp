#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff161d24 };
    const juce::Colour backgroundBottom { 0xff0b0f13 };
    const juce::Colour accent           { 0xff3fa9d9 };
    const juce::Colour accentDim        { 0xff2a6076 };
    const juce::Colour textPrimary      { 0xffe8f1f6 };
    const juce::Colour textSecondary    { 0xff8fa3af };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Level where gain reduction starts." },
        { ParamIDs::ratio,     "RATIO",     "Ratio",     "How far the signal above the threshold is reduced." },
        { ParamIDs::attack,    "ATTACK",    "Attack",    "How quickly the compressor reacts to a transient." },
        { ParamIDs::release,   "RELEASE",   "Release",   "How quickly the gain comes back after the signal falls." },
        { ParamIDs::knee,      "KNEE",      "Knee",      "Soft-knee width. 0 dB is a hard corner." },
        { ParamIDs::makeup,    "MAKEUP",    "Makeup",    "Gain added after compression." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Parallel blend between the dry and the compressed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 7,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (26);
    }
}

MyFirstCompressorAudioProcessorEditor::MyFirstCompressorAudioProcessorEditor (MyFirstCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);

    titleLabel.setText ("MyFirstCompressor", juce::dontSendNotification);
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
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.55f));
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

        // A combo box would not report a click on the already selected item, so
        // a menu is the only way to reload a preset after turning a knob. The
        // host may destroy the editor while the menu is open.
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton),
                            [safe = juce::Component::SafePointer<MyFirstCompressorAudioProcessorEditor> (this)] (int result)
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

    setSize (560, 400);
    setResizeLimits (560, 400, 1000, 700);

    updateStatusLabel();
    startTimerHz (15);
}

MyFirstCompressorAudioProcessorEditor::~MyFirstCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstCompressorAudioProcessorEditor::timerCallback()
{
    updateStatusLabel();

    presetButton.setButtonText (processorRef.getProgramName (processorRef.getCurrentProgram()));

    const auto reduction = processorRef.getGainReductionDb();
    const auto decayed = juce::jmax (reduction, reductionDisplayDb * 0.9f);

    if (std::abs (decayed - reductionDisplayDb) > 1.0e-3f)
    {
        reductionDisplayDb = decayed;
        repaint();
    }
}

void MyFirstCompressorAudioProcessorEditor::updateStatusLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("waiting for audio device", juce::dontSendNotification);
        return;
    }

    const juce::String text = juce::String (sampleRate / 1000.0, 1) + " kHz   "
                            + juce::String (processorRef.getActiveChannelCount()) + " ch   "
                            + juce::String (processorRef.getCurrentBlockSize()) + " samples";

    infoLabel.setText (text, juce::dontSendNotification);
    statusLabel.setText ("GR " + juce::String (reductionDisplayDb, 1) + " dB",
                         juce::dontSendNotification);
}

//==============================================================================
void MyFirstCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

    g.setColour (accent.withAlpha (0.85f));
    g.fillRoundedRectangle (16.0f, 50.0f, 48.0f, 2.5f, 1.25f);

    drawGainReduction (g, meterArea (getLocalBounds()));

    g.setColour (textSecondary.withAlpha (0.3f));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 8.0f, 1.0f);
}

void MyFirstCompressorAudioProcessorEditor::drawGainReduction (juce::Graphics& g,
                                                               juce::Rectangle<int> area) const
{
    if (area.isEmpty())
        return;

    auto bar = area.withHeight (8);

    g.setColour (textSecondary.withAlpha (0.15f));
    g.fillRoundedRectangle (bar.toFloat(), 4.0f);

    // 24 dB of reduction fills the bar; it is the top of the makeup range, so
    // the meter covers what the plugin can actually do.
    const auto amount = juce::jlimit (0.0f, 1.0f, reductionDisplayDb / 24.0f);

    if (amount > 0.0f)
    {
        auto filled = bar.withWidth (juce::roundToInt ((float) bar.getWidth() * amount));

        g.setColour (reductionDisplayDb > 12.0f ? juce::Colour (0xffe0c04a) : accent);
        g.fillRoundedRectangle (filled.toFloat(), 4.0f);
    }

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("GAIN REDUCTION", area.translated (0, -14), juce::Justification::centredLeft);
}

//==============================================================================
void MyFirstCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    area.removeFromBottom (26);   // the meter is painted, not laid out

    auto titleRow = area.removeFromTop (34);
    titleLabel.setBounds (titleRow);

    area.removeFromTop (6);

    auto statusRow = area.removeFromTop (26);
    bypassButton.setBounds (statusRow.removeFromRight (92));
    statusRow.removeFromRight (8);
    presetButton.setBounds (statusRow.removeFromLeft (juce::jmin (170, statusRow.getWidth())));
    statusRow.removeFromLeft (10);
    statusLabel.setBounds (statusRow);

    area.removeFromTop (10);

    infoLabel.setBounds (area.removeFromBottom (18));
    area.removeFromBottom (8);

    // Two rows: threshold / ratio / attack / release, then knee / makeup / mix.
    constexpr int rowGap = 10;
    constexpr int columns = 4;
    const auto rowHeight = (area.getHeight() - rowGap) / 2;

    for (int row = 0; row < 2; ++row)
    {
        if (row > 0)
            area.removeFromTop (rowGap);

        auto rowArea = area.removeFromTop (rowHeight);

        for (int column = 0; column < columns; ++column)
        {
            auto cell = rowArea.removeFromLeft (rowArea.getWidth() / (columns - column));
            const auto knobIndex = row * columns + column;

            if (knobIndex >= (int) knobs.size())
                break;

            auto& knob = knobs[(size_t) knobIndex];

            knob.label.setBounds (cell.removeFromTop (16));
            knob.slider.setBounds (cell.reduced (4, 0));
        }
    }
}
