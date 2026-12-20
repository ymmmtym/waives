#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff20222c };
    const juce::Colour backgroundBottom { 0xff0c0d12 };
    const juce::Colour accent           { 0xffe0b252 };
    const juce::Colour accentDim        { 0xff7a6229 };
    const juce::Colour textPrimary      { 0xfff2eee4 };
    const juce::Colour textSecondary    { 0xff9a9587 };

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

    void styleCombo (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff181a22));
        box.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.4f));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::arrowColourId, accent);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::depth,  "DEPTH",  "How far the gain falls at the start of each cycle." },
        { ParamIDs::curve,  "CURVE",  "Shape of the recovery between the dip and the next cycle." },
        { ParamIDs::offset, "OFFSET", "Moves the dip earlier or later inside the cycle." },
        { ParamIDs::smooth, "SMOOTH", "Slew applied to the gain, which removes clicks." },
        { ParamIDs::mix,    "MIX",    "Blend between dry input and shaped signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> envelopeArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        area.removeFromTop (96);
        return area.removeFromTop (110);
    }
}

MyFirstVolumeShaperAudioProcessorEditor::MyFirstVolumeShaperAudioProcessorEditor (
        MyFirstVolumeShaperAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 460, 1280, 820);

    titleLabel.setText ("MyFirstVolumeShaper", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setText ("Tempo-synced volume envelope (duck / ramp / swell)",
                         juce::dontSendNotification);
    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    styleKnobLabel (rateLabel, "RATE");
    styleKnobLabel (shapeLabel, "SHAPE");
    addAndMakeVisible (rateLabel);
    addAndMakeVisible (shapeLabel);

    styleCombo (rateBox);
    styleCombo (shapeBox);
    rateBox.setComponentID ("rateBox");
    shapeBox.setComponentID ("shapeBox");
    addAndMakeVisible (rateBox);
    addAndMakeVisible (shapeBox);

    rateAttachment  = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::rate, rateBox);
    shapeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::shape, shapeBox);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.label);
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
    setSize (720, 460);
    startTimerHz (30);
}

MyFirstVolumeShaperAudioProcessorEditor::~MyFirstVolumeShaperAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstVolumeShaperAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = envelopeArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawEnvelope (g, area.reduced (2));

    g.setColour (accentDim.withAlpha (0.7f));
    g.drawHorizontalLine (getHeight() - 76, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstVolumeShaperAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto comboRow = area.removeFromTop (48);
    auto rateCell = comboRow.removeFromLeft (140);
    rateLabel.setBounds (rateCell.removeFromTop (14));
    rateBox.setBounds (rateCell.reduced (0, 2));

    auto shapeCell = comboRow.removeFromLeft (140);
    shapeLabel.setBounds (shapeCell.removeFromTop (14));
    shapeBox.setBounds (shapeCell.reduced (0, 2));

    area.removeFromTop (110);   // the envelope panel painted behind the knobs

    auto footer = area.removeFromBottom (60);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    infoLabel.setBounds (footer);

    // One row of five knobs.
    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(),
                                          cellWidth,
                                          area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstVolumeShaperAudioProcessorEditor::timerCallback()
{
    const auto gain = processorRef.getCurrentGain();
    gainDisplay += (gain - gainDisplay) * 0.35f;

    updateInfoLabel();
    repaint (envelopeArea (getLocalBounds()));
}

void MyFirstVolumeShaperAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  gain "
                                 + juce::String (juce::Decibels::gainToDecibels (gainDisplay, -60.0f), 1)
                                 + " dB"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstVolumeShaperAudioProcessorEditor::drawEnvelope (juce::Graphics& g,
                                                             juce::Rectangle<int> area) const
{
    if (area.getWidth() < 4 || area.getHeight() < 4)
        return;

    g.setColour (accentDim.withAlpha (0.25f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    juce::Path curve;
    const auto steps = juce::jmax (2, area.getWidth());

    for (int x = 0; x < steps; ++x)
    {
        const auto phase = (float) x / (float) (steps - 1);
        const auto gain = juce::jlimit (0.0f, 1.0f, processorRef.computeEnvelope (phase));

        const auto point = juce::Point<float> ((float) area.getX() + (float) x,
                                               (float) area.getBottom() - gain * (float) area.getHeight());

        if (x == 0)
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (1.6f));

    const auto y = (float) area.getBottom() - juce::jlimit (0.0f, 1.0f, gainDisplay)
                                                * (float) area.getHeight();

    g.setColour (textPrimary.withAlpha (0.45f));
    g.drawHorizontalLine ((int) y, (float) area.getX(), (float) area.getRight());
}
