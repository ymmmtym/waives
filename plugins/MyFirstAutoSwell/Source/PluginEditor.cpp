#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1d2431 };
    const juce::Colour backgroundBottom { 0xff0d1219 };
    const juce::Colour accent           { 0xff6aa9ff };
    const juce::Colour accentDim        { 0xff35547a };
    const juce::Colour textPrimary      { 0xffe8eef7 };
    const juce::Colour textSecondary    { 0xff8c9aac };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Input level above which a note re-triggers the swell." },
        { ParamIDs::swell,     "SWELL",     "Swell",     "Time the gain takes to climb from silence to unity after a trigger." },
        { ParamIDs::curve,     "CURVE",     "Curve",     "Shape of the swell: fast, linear or slow-then-rush." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and the swelled signal." },
        { ParamIDs::output,    "OUTPUT",    "Output",    "Make-up gain after the swell." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");
}

MyFirstAutoSwellAudioProcessorEditor::MyFirstAutoSwellAudioProcessorEditor (
        MyFirstAutoSwellAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 360, 1200, 700);

    titleLabel.setText ("MyFirstAutoSwell", juce::dontSendNotification);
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

    meterLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                       12.0f, juce::Font::plain)));
    meterLabel.setColour (juce::Label::textColourId, accent);
    meterLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (meterLabel);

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

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (680, 360);
    startTimerHz (12);
}

MyFirstAutoSwellAudioProcessorEditor::~MyFirstAutoSwellAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoSwellAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 58, 16.0f, (float) getWidth() - 16.0f);

    // Swell-gain bar: full width is unity gain.
    auto bar = juce::Rectangle<int> (16, 74, getWidth() - 32, 10);

    g.setColour (textSecondary.withAlpha (0.18f));
    g.fillRoundedRectangle (bar.toFloat(), 3.0f);

    const auto proportion = juce::jlimit (0.0f, 1.0f, displayedSwellGain);

    if (proportion > 0.0f)
    {
        g.setColour (accent);
        g.fillRoundedRectangle (bar.withWidth (juce::roundToInt ((float) bar.getWidth() * proportion))
                                   .toFloat(), 3.0f);
    }
}

void MyFirstAutoSwellAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (42);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));
    meterLabel.setBounds (area.removeFromTop (20));

    // Leaves room for the meter bar drawn in paint().
    area.removeFromTop (18);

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
void MyFirstAutoSwellAudioProcessorEditor::timerCallback()
{
    // Instant attack, slow release: the bar follows the swell up and drifts
    // back down after the note has finished.
    const auto peak = processorRef.getSwellGain();
    displayedSwellGain = juce::jmax (peak, displayedSwellGain * 0.88f);

    meterLabel.setText ("SWELL  " + juce::String (displayedSwellGain * 100.0f, 0) + " %",
                        juce::dontSendNotification);
    repaint();
    updateInfoLabel();
}

void MyFirstAutoSwellAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
