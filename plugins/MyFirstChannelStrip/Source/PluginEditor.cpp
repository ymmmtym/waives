#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff223038 };
    const juce::Colour backgroundBottom { 0xff0d1216 };
    const juce::Colour accent           { 0xff4ec9a5 };
    const juce::Colour accentDim        { 0xff2a6b5b };
    const juce::Colour textPrimary      { 0xfff2f5f4 };
    const juce::Colour textSecondary    { 0xff8fa3a3 };

    void styleKnobLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }

    void styleRotary (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 16);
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
        const char* description;
    };

    // Two rows: the front end (trim, filters, EQ) then the dynamics and output.
    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::input,     "INPUT",  "Input trim before the filter section." },
        { ParamIDs::hpf,       "HPF",    "High-pass corner. Switch the HPF on to hear it." },
        { ParamIDs::lowGain,   "LOW",    "Low shelf at 100 Hz." },
        { ParamIDs::midFreq,   "MID FREQ", "Centre of the mid bell." },
        { ParamIDs::midGain,   "MID",    "Gain of the mid bell." },
        { ParamIDs::midQ,      "MID Q",  "Width of the mid bell." },
        { ParamIDs::highGain,  "HIGH",   "High shelf at 8 kHz." },
        { ParamIDs::threshold, "THRESH", "Compressor threshold." },
        { ParamIDs::ratio,     "RATIO",  "Compressor ratio. 1:1 turns the compressor off." },
        { ParamIDs::attack,    "ATTACK", "How quickly gain reduction reaches its target." },
        { ParamIDs::release,   "RELEASE", "How quickly the gain returns to unity." },
        { ParamIDs::knee,      "KNEE",   "Soft-knee width. 0 dB is a hard knee." },
        { ParamIDs::makeup,    "MAKEUP", "Make-up gain after the compressor." },
        { ParamIDs::output,    "OUTPUT", "Output trim." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 14,
                   "the knob list and the attachments must stay the same length");

    constexpr int columns = 7;
    constexpr float meterRangeDb = 24.0f;
}

MyFirstChannelStripAudioProcessorEditor::MyFirstChannelStripAudioProcessorEditor (
        MyFirstChannelStripAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (840, 400, 1400, 700);

    titleLabel.setText ("MyFirstChannelStrip", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (21.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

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

    for (auto* button : { &hpfButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (button);
    }

    hpfAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::hpfOn, hpfButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (900, 440);
    startTimerHz (20);
}

MyFirstChannelStripAudioProcessorEditor::~MyFirstChannelStripAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstChannelStripAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto bounds = getLocalBounds().reduced (16);
    bounds.removeFromTop (30);

    auto meterRow = bounds.removeFromTop (26);
    auto meter = meterRow.removeFromLeft (juce::jmax (120, bounds.getWidth() - 200));
    drawGainReduction (g, meter);
}

void MyFirstChannelStripAudioProcessorEditor::drawGainReduction (juce::Graphics& g,
                                                                 juce::Rectangle<int> area) const
{
    const auto track = area.reduced (0, 8).toFloat();

    g.setColour (textSecondary.withAlpha (0.25f));
    g.fillRoundedRectangle (track, 3.0f);

    const auto proportion = juce::jlimit (0.0f, 1.0f, meterValue / meterRangeDb);
    const auto filled = track.withWidth (track.getWidth() * proportion);

    if (proportion > 0.0f)
    {
        g.setColour (accent);
        g.fillRoundedRectangle (filled, 3.0f);
    }

    g.setColour (textPrimary);
    g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                              12.0f, juce::Font::plain)));
    g.drawText ("GR  " + juce::String (meterValue, 1) + " dB", area, juce::Justification::centred,
                false);
}

void MyFirstChannelStripAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (16);

    auto titleRow = bounds.removeFromTop (30);
    titleLabel.setBounds (titleRow.removeFromLeft (260));
    hpfButton.setBounds (titleRow.removeFromRight (70));
    bypassButton.setBounds (titleRow.removeFromRight (90));

    bounds.removeFromTop (30);

    const auto rowHeight = bounds.getHeight() / 2;

    for (int row = 0; row < 2; ++row)
    {
        auto rowArea = bounds.removeFromTop (rowHeight);
        const auto cellWidth = rowArea.getWidth() / columns;

        for (int columnIndex = 0; columnIndex < columns; ++columnIndex)
        {
            auto cell = rowArea.removeFromLeft (cellWidth).reduced (2);
            auto& knob = knobs[(size_t) (row * columns + columnIndex)];

            knob.label.setBounds (cell.removeFromTop (16));
            knob.slider.setBounds (cell);
        }
    }
}

//==============================================================================
void MyFirstChannelStripAudioProcessorEditor::timerCallback()
{
    const auto value = processorRef.readGainReductionDb();

    if (std::abs (value - meterValue) < 0.05f)
        return;

    meterValue = value;
    repaint();
}
