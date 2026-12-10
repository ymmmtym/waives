#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2333 };
    const juce::Colour backgroundBottom { 0xff0c1017 };
    const juce::Colour accent           { 0xffe0a54a };
    const juce::Colour accentDim        { 0xff7a5c26 };
    const juce::Colour textPrimary      { 0xffeef0f4 };
    const juce::Colour textSecondary    { 0xff8d95a3 };

    constexpr float maximumMeterDb = 24.0f;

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Key level where ducking starts." },
        { ParamIDs::depth,     "DEPTH",     "Depth",     "Maximum amount the main signal is pulled down." },
        { ParamIDs::attack,    "ATTACK",    "Attack",    "How quickly the ducking reaches its target." },
        { ParamIDs::release,   "RELEASE",   "Release",   "How quickly the signal returns after the key falls." },
        { ParamIDs::hold,      "HOLD",      "Hold",      "Time the ducking is held before the release starts." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (320);
    }
}

MyFirstDuckerAudioProcessorEditor::MyFirstDuckerAudioProcessorEditor (MyFirstDuckerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 380, 1200, 800);

    titleLabel.setText ("MyFirstDucker", juce::dontSendNotification);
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
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    gainReductionLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    gainReductionLabel.setColour (juce::Label::textColourId, textSecondary);
    gainReductionLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (gainReductionLabel);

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

        attachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID, knob.slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (620, 380);
    startTimerHz (30);
}

MyFirstDuckerAudioProcessorEditor::~MyFirstDuckerAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstDuckerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (meter.toFloat(), 4.0f, 1.0f);

    drawGainReduction (g, meter.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstDuckerAudioProcessorEditor::drawGainReduction (juce::Graphics& g,
                                                           juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, gainReductionDisplay / maximumMeterDb);

    if (proportion > 0.001f)
    {
        auto filled = area.toFloat();
        filled.setWidth (filled.getWidth() * proportion);

        g.setColour (accent.withAlpha (0.85f));
        g.fillRoundedRectangle (filled, 3.0f);
    }

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("0", area.removeFromLeft (12), juce::Justification::centredLeft, false);
    g.drawText (juce::String ((int) maximumMeterDb) + " dB",
                area.removeFromRight (40), juce::Justification::centredRight, false);
}

void MyFirstDuckerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto meterColumn = footer.removeFromLeft (320);
    gainReductionLabel.setBounds (meterColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // One row of five knobs.
    const auto columns = (int) knobs.size();
    const auto cellWidth = area.getWidth() / columns;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(),
                                          cellWidth, area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstDuckerAudioProcessorEditor::timerCallback()
{
    const auto reduction = processorRef.getGainReductionDb();
    gainReductionDisplay = juce::jmax (reduction, gainReductionDisplay * 0.82f);

    gainReductionLabel.setText ("GAIN REDUCTION   " + juce::String (gainReductionDisplay, 1) + " dB",
                                juce::dontSendNotification);

    updateInfoLabel();
    repaint();
}

void MyFirstDuckerAudioProcessorEditor::updateInfoLabel()
{
    const auto channels = processorRef.getActiveChannelCount();
    const auto key = processorRef.isUsingSidechain() ? "sidechain" : "main input (no sidechain)";

    infoLabel.setText (juce::String (channels) + " ch  |  key: " + key + "  |  "
                           + juce::String (processorRef.getCurrentSampleRate() / 1000.0, 1) + " kHz / "
                           + juce::String (processorRef.getCurrentBlockSize()) + " smp",
                       juce::dontSendNotification);
}
