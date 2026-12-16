#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2432 };
    const juce::Colour backgroundBottom { 0xff0c1119 };
    const juce::Colour accent           { 0xff6f9cff };
    const juce::Colour accentDim        { 0xff3a5686 };
    const juce::Colour textPrimary      { 0xffe8eefc };
    const juce::Colour textSecondary    { 0xff8b9ab4 };

    constexpr int headerHeight = 56;
    constexpr int footerHeight = 56;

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
        { ParamIDs::lowTime,       "LOW TIME",   "Low Time",       "Delay time of the low band." },
        { ParamIDs::midTime,       "MID TIME",   "Mid Time",       "Delay time of the mid band." },
        { ParamIDs::highTime,      "HIGH TIME",  "High Time",      "Delay time of the high band." },
        { ParamIDs::lowFeedback,   "LOW FB",     "Low Feedback",   "How much of each low-band echo is fed back." },
        { ParamIDs::midFeedback,   "MID FB",     "Mid Feedback",   "How much of each mid-band echo is fed back." },
        { ParamIDs::highFeedback,  "HIGH FB",    "High Feedback",  "How much of each high-band echo is fed back." },
        { ParamIDs::lowLevel,      "LOW LEVEL",  "Low Level",      "Wet level of the low band." },
        { ParamIDs::midLevel,      "MID LEVEL",  "Mid Level",      "Wet level of the mid band." },
        { ParamIDs::highLevel,     "HIGH LEVEL", "High Level",     "Wet level of the high band." },
        { ParamIDs::lowCrossover,  "LOW XOVER",  "Low Crossover",  "Low / mid crossover frequency." },
        { ParamIDs::highCrossover, "HIGH XOVER", "High Crossover", "Mid / high crossover frequency." },
        { ParamIDs::mix,           "MIX",        "Mix",            "Blend between dry input and the delayed bands." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 12,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMultibandDelayAudioProcessorEditor::MyFirstMultibandDelayAudioProcessorEditor (
        MyFirstMultibandDelayAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (860, 360, 1300, 620);

    titleLabel.setText ("MyFirstMultibandDelay", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    subtitleLabel.setText ("three-band delay with per-band time, feedback and level",
                           juce::dontSendNotification);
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
    setSize (940, 420);
    startTimerHz (5);
}

MyFirstMultibandDelayAudioProcessorEditor::~MyFirstMultibandDelayAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandDelayAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = getLocalBounds().reduced (16);
    area.removeFromTop (headerHeight);
    auto footer = area.removeFromBottom (footerHeight);

    g.setColour (accentDim);
    g.drawHorizontalLine (footer.getY() - 4, 16.0f, (float) getWidth() - 16.0f);

    // A thin band above each knob row keeps the two rows visually separated
    // without adding labels that would compete with the parameter names.
    const auto rowsTop = (float) area.getY();
    const auto rowHeight = (float) area.getHeight() / 2.0f;

    g.setColour (textSecondary.withAlpha (0.08f));
    g.drawHorizontalLine ((int) (rowsTop + rowHeight), 20.0f, (float) getWidth() - 20.0f);
}

void MyFirstMultibandDelayAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (headerHeight);
    titleLabel.setBounds (header.removeFromTop (30));
    subtitleLabel.setBounds (header);

    auto footer = area.removeFromBottom (footerHeight);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    infoLabel.setBounds (footer);

    area.removeFromTop (8);

    constexpr int rows = 2;
    constexpr int columns = 6;
    const auto rowHeight = area.getHeight() / rows;
    const auto columnWidth = area.getWidth() / columns;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto row = (int) index / columns;
        const auto column = (int) index % columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * columnWidth,
                                          area.getY() + row * rowHeight,
                                          columnWidth, rowHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultibandDelayAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMultibandDelayAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto lowCrossover = apvts.getRawParameterValue (ParamIDs::lowCrossover)->load();
    const auto highCrossover = apvts.getRawParameterValue (ParamIDs::highCrossover)->load();

    const auto formatHertz = [] (float hertz)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (juce::roundToInt (hertz)) + " Hz";
    };

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    infoLabel.setText (juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  LR4 "
                           + formatHertz (lowCrossover) + " / " + formatHertz (highCrossover),
                       juce::dontSendNotification);
}
