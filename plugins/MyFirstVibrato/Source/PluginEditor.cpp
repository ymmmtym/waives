#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2733 };
    const juce::Colour backgroundBottom { 0xff0b1116 };
    const juce::Colour accent           { 0xff6fd0a8 };
    const juce::Colour accentDim        { 0xff2e6f5b };
    const juce::Colour textPrimary      { 0xffeaf5f0 };
    const juce::Colour textSecondary    { 0xff8ba39a };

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
        { ParamIDs::rate,   "RATE",   "Rate",   "Speed of the pitch modulation." },
        { ParamIDs::depth,  "DEPTH",  "Depth",  "Peak delay swing; this sets how far the pitch bends." },
        { ParamIDs::stereo, "STEREO", "Stereo", "Phase offset between left and right." },
        { ParamIDs::mix,    "MIX",    "Mix",    "Blend between dry input and modulated signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> curveArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (260);
    }
}

MyFirstVibratoAudioProcessorEditor::MyFirstVibratoAudioProcessorEditor (
        MyFirstVibratoAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1200, 800);

    titleLabel.setText ("MyFirstVibrato", juce::dontSendNotification);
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

    delayLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    delayLabel.setColour (juce::Label::textColourId, textSecondary);
    delayLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (delayLabel);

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
    setSize (640, 400);
    startTimerHz (30);
}

MyFirstVibratoAudioProcessorEditor::~MyFirstVibratoAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstVibratoAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = curveArea (getLocalBounds());
    area.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawModulation (g, area.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstVibratoAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto curveColumn = footer.removeFromLeft (260);
    delayLabel.setBounds (curveColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // One row of four knobs.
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
void MyFirstVibratoAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (curveArea (getLocalBounds()));
}

void MyFirstVibratoAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    delayLabel.setText ("DELAY  " + juce::String (processorRef.getCurrentDelayMilliseconds(), 2)
                            + " ms",
                        juce::dontSendNotification);
}

void MyFirstVibratoAudioProcessorEditor::drawModulation (juce::Graphics& g,
                                                         juce::Rectangle<int> area) const
{
    if (area.isEmpty())
        return;

    const auto depth = apvts.getRawParameterValue (ParamIDs::depth)->load();
    const auto depthFraction = juce::jlimit (0.0f, 1.0f, depth / MyFirstVibratoAudioProcessor::maxDepthMilliseconds);

    g.setColour (accentDim.withAlpha (0.35f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    // Two LFO cycles across the width, drawn as the delay it produces.
    juce::Path path;
    const auto width = (float) area.getWidth();
    const auto height = (float) area.getHeight();
    const auto top = (float) area.getY();
    const auto left = (float) area.getX();

    path.startNewSubPath (left, top + height);

    for (int x = 0; x <= (int) width; ++x)
    {
        const auto phase = (float) x / width * 2.0f;
        const auto modulation = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * phase);
        const auto y = top + height - modulation * depthFraction * (height - 2.0f);
        path.lineTo (left + (float) x, y);
    }

    path.lineTo (left + width, top + height);
    path.closeSubPath();

    g.setColour (accent.withAlpha (0.35f));
    g.fillPath (path);

    g.setColour (accent);
    g.strokePath (path, juce::PathStrokeType (1.5f));

    // Current tap position as a dot on the right edge.
    const auto current = juce::jlimit (0.0f, 1.0f,
                                       processorRef.getCurrentDelayMilliseconds()
                                           / MyFirstVibratoAudioProcessor::maxDepthMilliseconds);
    g.fillEllipse (left + width - 4.0f, top + height - current * height - 3.0f, 6.0f, 6.0f);
}
