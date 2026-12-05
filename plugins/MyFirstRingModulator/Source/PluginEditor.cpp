#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff221c30 };
    const juce::Colour backgroundBottom { 0xff100d18 };
    const juce::Colour accent           { 0xffb28cff };
    const juce::Colour accentDim        { 0xff5b4a8a };
    const juce::Colour textPrimary      { 0xfff0ecfa };
    const juce::Colour textSecondary    { 0xff9b93b0 };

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
        { ParamIDs::frequency, "FREQUENCY", "Frequency", "Carrier frequency that shifts the spectrum." },
        { ParamIDs::spread,    "SPREAD",    "Spread",    "Carrier phase offset between left and right." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and modulated signal." },
        { ParamIDs::output,    "OUTPUT",    "Output",    "Gain applied after modulation." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> scopeArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        area.removeFromTop (52);
        area.removeFromBottom (126);
        return area;
    }
}

MyFirstRingModulatorAudioProcessorEditor::MyFirstRingModulatorAudioProcessorEditor (
        MyFirstRingModulatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 360, 1000, 700);

    titleLabel.setText ("MyFirstRingModulator", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("carrier x input  ->  sum and difference", juce::dontSendNotification);
    subtitleLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    subtitleLabel.setColour (juce::Label::textColourId, textSecondary);
    subtitleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (subtitleLabel);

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
    setSize (560, 400);
    startTimerHz (20);
}

MyFirstRingModulatorAudioProcessorEditor::~MyFirstRingModulatorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstRingModulatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto scope = scopeArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (scope.toFloat(), 4.0f, 1.0f);

    drawCarrier (g, scope.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstRingModulatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    auto footer = area.removeFromBottom (30);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    infoLabel.setBounds (footer);

    auto knobRow = area.removeFromBottom (96);
    knobRow.removeFromTop (16);   // the scope keeps the space above the knobs

    const auto cellWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (knobRow.getX() + (int) index * cellWidth,
                                          knobRow.getY(), cellWidth, knobRow.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstRingModulatorAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (scopeArea (getLocalBounds()));
}

void MyFirstRingModulatorAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstRingModulatorAudioProcessorEditor::drawCarrier (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    if (area.getWidth() < 8 || area.getHeight() < 8)
        return;

    const auto frequency = apvts.getRawParameterValue (ParamIDs::frequency)->load();
    const auto mix = apvts.getRawParameterValue (ParamIDs::mix)->load() * 0.01f;

    // Two cycles per octave above 20 Hz keeps the picture readable from 20 Hz to
    // 5 kHz without drawing thousands of cycles.
    const auto cycles = 1.0f + 6.0f * juce::jlimit (0.0f, 1.0f,
                                                    std::log2 (juce::jmax (20.0f, frequency) / 20.0f)
                                                        / std::log2 (5000.0f / 20.0f));

    juce::Path path;
    const auto centreY = (float) area.getCentreY();
    const auto amplitude = (float) area.getHeight() * 0.4f * mix;

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto phase = juce::MathConstants<float>::twoPi * cycles
                           * (float) x / (float) area.getWidth();
        const auto y = centreY - amplitude * std::sin (phase);

        if (x == 0)
            path.startNewSubPath ((float) area.getX(), y);
        else
            path.lineTo ((float) area.getX() + (float) x, y);
    }

    g.setColour (accent.withAlpha (0.8f));
    g.strokePath (path, juce::PathStrokeType (1.6f));
}
