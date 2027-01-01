#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2430 };
    const juce::Colour backgroundBottom { 0xff080c11 };
    const juce::Colour accent           { 0xff5fb6e8 };
    const juce::Colour accentDim        { 0xff2f5d78 };
    const juce::Colour textPrimary      { 0xffeef5fa };
    const juce::Colour textSecondary    { 0xff8fa5b6 };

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
        { ParamIDs::midDrive,  "MID DRIVE",  "Mid Drive",  "Saturation on the centre of the image." },
        { ParamIDs::sideDrive, "SIDE DRIVE", "Side Drive", "Saturation on the stereo difference." },
        { ParamIDs::tone,      "TONE",       "Tone",       "Tilt: positive is brighter, negative is darker." },
        { ParamIDs::mix,       "MIX",        "Mix",        "Blend between the dry input and the saturated signal." },
        { ParamIDs::output,    "OUTPUT",     "Output",     "Output gain after the mix." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");
}

MyFirstMidSideSaturatorAudioProcessorEditor::MyFirstMidSideSaturatorAudioProcessorEditor (
    MyFirstMidSideSaturatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 400, 1200, 760);

    titleLabel.setText ("MyFirstMidSideSaturator", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    characterLabel.setText ("CHARACTER", juce::dontSendNotification);
    characterLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    characterLabel.setColour (juce::Label::textColourId, textSecondary);
    characterLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (characterLabel);

    characterBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    characterBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    characterBox.setColour (juce::ComboBox::textColourId, textPrimary);
    characterBox.setColour (juce::ComboBox::arrowColourId, accent);
    characterBox.setTitle ("Character");
    characterBox.setDescription ("Saturation curve: soft, tape or tube.");
    characterBox.setTooltip ("Saturation curve: soft, tape or tube.");
    addAndMakeVisible (characterBox);
    characterAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::character,
                                                                characterBox);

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

    autoGainButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    autoGainButton.setColour (juce::ToggleButton::tickColourId, accent);
    autoGainButton.setTooltip ("Keep the level constant as the drive changes.");
    addAndMakeVisible (autoGainButton);
    autoGainAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::autoGain,
                                                             autoGainButton);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (2);

    setSize (680, 400);
}

MyFirstMidSideSaturatorAudioProcessorEditor::~MyFirstMidSideSaturatorAudioProcessorEditor()
{
    stopTimer();
}

void MyFirstMidSideSaturatorAudioProcessorEditor::timerCallback()
{
    refreshStatus();
}

void MyFirstMidSideSaturatorAudioProcessorEditor::refreshStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto status = sampleRate > 0.0
                            ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                  + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                                  + "  |  " + juce::String (processorRef.getLatency()) + " spl latency"
                            : juce::String ("not prepared");

    if (statusLabel.getText() != status)
        statusLabel.setText (status, juce::dontSendNotification);
}

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 70, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMidSideSaturatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto characterRow = area.removeFromTop (40);
    characterLabel.setBounds (characterRow.removeFromLeft (110));
    characterBox.setBounds (characterRow.removeFromLeft (180).reduced (0, 6));

    auto footer = area.removeFromBottom (54);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    autoGainButton.setBounds (footer.removeFromRight (120).withSizeKeepingCentre (110, 24));

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}
