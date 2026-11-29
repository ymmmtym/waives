#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1a1d24 };
    const juce::Colour backgroundBottom { 0xff0d0f13 };
    const juce::Colour accent           { 0xff4fc3a1 };
    const juce::Colour accentDim        { 0xff2c6f5c };
    const juce::Colour textPrimary      { 0xffeef1f5 };
    const juce::Colour textSecondary    { 0xff8b929e };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Level where compression starts. Lower means more of the signal is compressed." },
        { ParamIDs::ratio,     "RATIO",     "Ratio",     "How much the signal above the threshold is reduced. 1:1 is off." },
        { ParamIDs::attack,    "ATTACK",    "Attack",    "How fast the gain reduction reaches a louder passage." },
        { ParamIDs::release,   "RELEASE",   "Release",   "How fast the gain returns after the signal drops." },
        { ParamIDs::knee,      "KNEE",      "Knee",      "Softness of the corner at the threshold. 0 dB is a hard knee." },
        { ParamIDs::sidechain, "SIDECHAIN", "Sidechain", "High-pass on the detector, so bass does not pump the whole bus." },
        { ParamIDs::makeup,    "MAKEUP",    "Makeup",    "Gain added after compression." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend of the compressed signal with the dry input." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    // paint() and resized() both need these, so the meter cannot drift away
    // from the layout.
    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromBottom (22);
    }
}

MyFirstBusCompressorAudioProcessorEditor::MyFirstBusCompressorAudioProcessorEditor (
        MyFirstBusCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 400, 1000, 720);

    titleLabel.setText ("MyFirstBusCompressor", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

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
        // turning a knob could never restore it.
        // The menu outlives this call, and the host can destroy the editor while
        // it is open, so hold a safe pointer rather than `this`.
        juce::Component::SafePointer<MyFirstBusCompressorAudioProcessorEditor> safeThis (this);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetButton),
                            [safeThis] (int result)
                            {
                                if (safeThis != nullptr && result > 0)
                                    safeThis->processorRef.setCurrentProgram (result - 1);
                            });
    };
    addAndMakeVisible (presetButton);

    bypassButton.setTooltip ("Bypass the compressor. The dry signal is crossfaded in, so there is no click.");
    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 400);
    startTimerHz (30);
}

MyFirstBusCompressorAudioProcessorEditor::~MyFirstBusCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstBusCompressorAudioProcessorEditor::timerCallback()
{
    // Fast attack, slow fall-back, so a short gain dip stays readable.
    const auto reduction = processorRef.getGainReductionDb();
    gainReductionDisplay = juce::jmax (reduction, gainReductionDisplay * 0.9f);

    const auto program = processorRef.getCurrentProgram();
    statusLabel.setText (processorRef.getProgramName (program) + "  |  "
                             + juce::String (processorRef.getCurrentSampleRate() / 1000.0, 1) + " kHz",
                         juce::dontSendNotification);

    repaint (meterArea (getLocalBounds()));
}

void MyFirstBusCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (backgroundBottom);

    juce::ColourGradient gradient (backgroundTop, 0.0f, 0.0f,
                                   backgroundBottom, 0.0f, (float) getHeight(), false);
    g.setGradientFill (gradient);
    g.fillRect (getLocalBounds());

    drawMeter (g, meterArea (getLocalBounds()));
}

void MyFirstBusCompressorAudioProcessorEditor::drawMeter (juce::Graphics& g,
                                                          juce::Rectangle<int> area) const
{
    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("GR", area.removeFromLeft (22), juce::Justification::centredLeft, false);

    const auto valueArea = area.removeFromRight (area.getWidth() - 60);
    g.setColour (accentDim.withAlpha (0.35f));
    g.fillRect (valueArea);

    // The bar spans 24 dB of gain reduction, which is as far as the meter is
    // ever expected to go.
    const auto fraction = juce::jlimit (0.0f, 1.0f, gainReductionDisplay / 24.0f);

    if (fraction > 0.0f)
    {
        auto filled = valueArea.withWidth ((int) (fraction * (float) valueArea.getWidth()));
        g.setColour (accent);
        g.fillRect (filled);
    }

    g.setColour (textPrimary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("-" + juce::String (gainReductionDisplay, 1) + " dB",
                area, juce::Justification::centredLeft, false);
}

void MyFirstBusCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (30);
    titleLabel.setBounds (header.removeFromLeft (header.getWidth() - 200));
    bypassButton.setBounds (header.removeFromRight (80));
    presetButton.setBounds (header.removeFromRight (100).reduced (4, 0));

    area.removeFromTop (4);
    statusLabel.setBounds (area.removeFromTop (16));

    area.removeFromBottom (26);   // meter, drawn in paint()

    constexpr int columns = 4;
    constexpr int rows = 2;

    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (14));
        knobs[index].slider.setBounds (cell);
    }
}
