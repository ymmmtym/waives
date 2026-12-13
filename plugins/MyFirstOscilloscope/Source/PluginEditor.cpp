#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff101a18 };
    const juce::Colour backgroundBottom { 0xff050a09 };
    const juce::Colour accent           { 0xff5fe3b0 };
    const juce::Colour accentDim        { 0xff2b6b58 };
    const juce::Colour triggerColour    { 0xffe8c35a };
    const juce::Colour textPrimary      { 0xffeef5f2 };
    const juce::Colour textSecondary    { 0xff8aa79e };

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
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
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

    void styleComboBox (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, accentDim.withAlpha (0.35f));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, accentDim);
        box.setColour (juce::ComboBox::arrowColourId, textSecondary);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::timeMs,       "TIME",     "Time window",   "How much audio the display shows, in milliseconds." },
        { ParamIDs::triggerLevel, "TRIGGER",  "Trigger level", "Sample value the waveform has to cross to start a new frame." },
        { ParamIDs::displayGain,  "GAIN",     "Display gain",  "Vertical zoom of the display only; the audio is untouched." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> graphArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).withTrimmedTop (44).withTrimmedBottom (160);
    }
}

MyFirstOscilloscopeAudioProcessorEditor::MyFirstOscilloscopeAudioProcessorEditor (
        MyFirstOscilloscopeAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1200, 800);

    titleLabel.setText ("MyFirstOscilloscope", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredRight);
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

        sliderAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                       knob.slider);
    }

    styleComboBox (channelBox);
    channelBox.setTooltip ("Channel or matrix signal fed to the scope.");
    addAndMakeVisible (channelBox);
    channelAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::channel, channelBox);

    styleComboBox (edgeBox);
    edgeBox.setTooltip ("Which direction the waveform must cross the trigger level.");
    addAndMakeVisible (edgeBox);
    edgeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::triggerEdge, edgeBox);

    for (auto* button : { &autoTriggerButton, &freezeButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (button);
    }

    autoTriggerButton.setTooltip ("Show the newest window when the trigger never fires.");
    freezeButton.setTooltip ("Hold the current waveform.");
    bypassButton.setTooltip ("Stop capturing new audio; the audio path is always dry.");

    autoTriggerAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::autoTrigger,
                                                                autoTriggerButton);
    freezeAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::freeze, freezeButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (760, 520);
    startTimerHz (30);
}

MyFirstOscilloscopeAudioProcessorEditor::~MyFirstOscilloscopeAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstOscilloscopeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto graph = graphArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (graph.toFloat(), 4.0f, 1.0f);

    g.setFont (juce::Font (juce::FontOptions (10.0f)));

    for (int division = 1; division < 8; ++division)
    {
        const auto x = graph.getX() + graph.getWidth() * division / 8;
        g.setColour (textSecondary.withAlpha (0.10f));
        g.drawVerticalLine (x, (float) graph.getY(), (float) graph.getBottom());
    }

    for (int step = 4; step >= 0; --step)
    {
        const auto level = (float) step * 0.5f - 1.0f;
        const auto y = graph.getCentreY() - (int) (level * 0.5f * (float) graph.getHeight());
        g.setColour (textSecondary.withAlpha (step == 2 ? 0.28f : 0.14f));
        g.drawHorizontalLine (y, (float) graph.getX(), (float) graph.getRight());

        if (step != 2)
        {
            g.setColour (textSecondary.withAlpha (0.55f));
            g.drawText (juce::String (level, 1), graph.getX() + 4, y - 11, 32, 12,
                        juce::Justification::centredLeft);
        }
    }

    if (auto* triggerParameter = apvts.getParameter (ParamIDs::triggerLevel))
    {
        const auto level = triggerParameter->convertFrom0to1 (triggerParameter->getValue());
        const auto y = graph.getCentreY() - (int) (level * 0.5f * (float) graph.getHeight());

        g.setColour (triggerColour.withAlpha (0.7f));
        g.drawHorizontalLine (y, (float) graph.getX(), (float) graph.getRight());
    }

    drawWaveform (g, graph.reduced (1));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstOscilloscopeAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromLeft (300));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (156);

    auto controls = footer.removeFromTop (34);

    channelBox.setBounds (controls.removeFromLeft (110).withSizeKeepingCentre (110, 26));
    controls.removeFromLeft (8);
    edgeBox.setBounds (controls.removeFromLeft (110).withSizeKeepingCentre (110, 26));
    controls.removeFromLeft (16);

    bypassButton.setBounds (controls.removeFromRight (90).withSizeKeepingCentre (90, 26));
    freezeButton.setBounds (controls.removeFromRight (90).withSizeKeepingCentre (90, 26));
    autoTriggerButton.setBounds (controls.removeFromRight (120).withSizeKeepingCentre (120, 26));

    footer.removeFromTop (8);
    const auto cellWidth = footer.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (footer.getX() + (int) index * cellWidth,
                                          footer.getY(), cellWidth, footer.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstOscilloscopeAudioProcessorEditor::timerCallback()
{
    if (processorRef.pullWaveform (samples.data(), numSamples))
    {
        const auto milliseconds = processorRef.getCurrentSampleRate() > 0.0
                                      ? 1000.0 * (double) numSamples
                                            / processorRef.getCurrentSampleRate()
                                      : 0.0;

        infoLabel.setText (juce::String (numSamples) + " samples  "
                               + juce::String (milliseconds, milliseconds < 10.0 ? 2 : 1) + " ms",
                           juce::dontSendNotification);
    }

    repaint();
}

void MyFirstOscilloscopeAudioProcessorEditor::drawWaveform (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 1 || area.getHeight() <= 1 || numSamples < 2)
        return;

    juce::Path curve;
    const auto halfHeight = 0.5f * (float) area.getHeight();

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto index = juce::jlimit (0, numSamples - 1,
                                         (int) std::lround ((double) x / (double) juce::jmax (1, area.getWidth() - 1)
                                                            * (double) (numSamples - 1)));
        const auto value = juce::jlimit (-1.0f, 1.0f, samples[(size_t) index]);
        const auto y = (float) area.getCentreY() - value * halfHeight;

        if (x == 0)
            curve.startNewSubPath ((float) area.getX(), y);
        else
            curve.lineTo ((float) (area.getX() + x), y);
    }

    g.setColour (accent.withAlpha (0.16f));
    g.strokePath (curve, juce::PathStrokeType (3.0f));

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (1.4f));
}
