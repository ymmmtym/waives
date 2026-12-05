#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff2b2438 };
    const juce::Colour backgroundBottom { 0xff120f18 };
    const juce::Colour accent           { 0xffc98bff };
    const juce::Colour accentDim        { 0xff6a4a85 };
    const juce::Colour textPrimary      { 0xfff0eaf5 };
    const juce::Colour textSecondary    { 0xff9b91a8 };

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
        { ParamIDs::bits,       "BITS",       "Bits",       "Quantiser resolution, from 1 to 16 bits." },
        { ParamIDs::downsample, "DOWNSAMPLE", "Downsample", "Sample-and-hold factor; higher values add more aliasing." },
        { ParamIDs::drive,      "DRIVE",      "Drive",      "Gain into the quantiser." },
        { ParamIDs::tone,       "TONE",       "Tone",       "Low-pass after the quantiser; 100 % leaves it open." },
        { ParamIDs::output,     "OUTPUT",     "Output",     "Output trim after the crusher." },
        { ParamIDs::mix,        "MIX",        "Mix",        "Blend between dry input and crushed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");
}

MyFirstBitCrusherAudioProcessorEditor::MyFirstBitCrusherAudioProcessorEditor (
        MyFirstBitCrusherAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1200, 800);

    titleLabel.setText ("MyFirstBitCrusher", juce::dontSendNotification);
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
    startTimerHz (10);
}

MyFirstBitCrusherAudioProcessorEditor::~MyFirstBitCrusherAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstBitCrusherAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 60, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstBitCrusherAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (44);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    constexpr int columns = 3;
    const auto rows = (int) (knobs.size() + columns - 1) / columns;
    const auto cellWidth = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstBitCrusherAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstBitCrusherAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    statusLabel.setText (sampleRate > 0.0
                             ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                   + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                             : "not prepared",
                         juce::dontSendNotification);

    const auto bits = (int) apvts.getRawParameterValue (ParamIDs::bits)->load();
    const auto factor = (int) apvts.getRawParameterValue (ParamIDs::downsample)->load();
    const auto step = 2.0f / (float) (1 << juce::jlimit (1, 16, bits));

    infoLabel.setText ("STEP " + juce::String (step, 5) + "  |  "
                           + juce::String (juce::jlimit (1, 16, bits)) + " bit  |  "
                           + juce::String (factor) + "x hold",
                       juce::dontSendNotification);
}
