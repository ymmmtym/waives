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

    void styleToggle (juce::ToggleButton& button)
    {
        button.setColour (juce::ToggleButton::textColourId, textPrimary);
        button.setColour (juce::ToggleButton::tickColourId, accent);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::time,     "TIME",     "Tap Spacing", "Distance between the taps." },
        { ParamIDs::taps,     "TAPS",     "Taps",        "How many taps the pattern repeats." },
        { ParamIDs::decay,    "DECAY",    "Tap Decay",   "Level drop from one tap to the next." },
        { ParamIDs::feedback, "FEEDBACK", "Feedback",    "How much of the taps is fed back into the line." },
        { ParamIDs::lowCut,   "LOW CUT",  "Low Cut",     "High-pass in the feedback path." },
        { ParamIDs::highCut,  "HIGH CUT", "High Cut",    "Low-pass in the feedback path." },
        { ParamIDs::width,    "WIDTH",    "Width",       "Spread of the taps across the stereo field." },
        { ParamIDs::mix,      "MIX",      "Mix",         "Blend between dry input and taps." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMultiTapDelayAudioProcessorEditor::MyFirstMultiTapDelayAudioProcessorEditor (MyFirstMultiTapDelayAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 400, 1200, 760);

    titleLabel.setText ("MyFirstMultiTapDelay", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    statusLabel.setText ("Rhythmic multi-tap delay with stereo spread", juce::dontSendNotification);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.6f));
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

    styleToggle (bypassButton);
    bypassButton.setComponentID ("bypassButton");
    bypassButton.setTooltip ("Crossfade back to the dry signal.");
    addAndMakeVisible (bypassButton);

    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (720, 440);
    startTimerHz (4);
}

MyFirstMultiTapDelayAudioProcessorEditor::~MyFirstMultiTapDelayAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 62, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultiTapDelayAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    infoLabel.setBounds (area.removeFromTop (20));

    constexpr int columns = 4;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    bypassButton.setBounds (footer.removeFromRight (110).reduced (0, 8));
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMultiTapDelayAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    const auto spacing = processorRef.getTapSpacingSamples();
    const auto spacingMilliseconds = spacing > 0.0f ? spacing / (float) sampleRate * 1000.0f : 0.0f;

    infoLabel.setText (juce::String (processorRef.getActiveTaps()) + " taps  |  "
                           + juce::String (spacingMilliseconds, 1) + " ms apart  |  "
                           + juce::String (sampleRate / 1000.0, 1) + " kHz",
                       juce::dontSendNotification);
}
