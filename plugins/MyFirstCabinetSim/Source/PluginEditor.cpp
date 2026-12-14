#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff2b2620 };
    const juce::Colour backgroundBottom { 0xff12100d };
    const juce::Colour accent           { 0xffd19a3f };
    const juce::Colour accentDim        { 0xff6b5227 };
    const juce::Colour textPrimary      { 0xfff4efe5 };
    const juce::Colour textSecondary    { 0xffa39a89 };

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
        { ParamIDs::mic,    "MIC",    "Mic Position", "Moves the virtual mic from the dust cap to the cone edge." },
        { ParamIDs::drive,  "DRIVE",  "Drive",        "Pushes the speaker model into soft saturation." },
        { ParamIDs::output, "OUTPUT", "Output",       "Output trim." },
        { ParamIDs::mix,    "MIX",    "Mix",          "Blend between the dry signal and the cabinet." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");
}

MyFirstCabinetSimAudioProcessorEditor::MyFirstCabinetSimAudioProcessorEditor (
        MyFirstCabinetSimAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 360, 1000, 700);

    titleLabel.setText ("MyFirstCabinetSim", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    cabinetLabel.setText ("CABINET", juce::dontSendNotification);
    cabinetLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    cabinetLabel.setColour (juce::Label::textColourId, textSecondary);
    addAndMakeVisible (cabinetLabel);

    cabinetBox.setComponentID ("cabinetBox");
    cabinetBox.setTitle ("Cabinet");
    cabinetBox.setDescription ("Speaker cabinet voicing.");
    cabinetBox.setTooltip ("Speaker cabinet voicing.");
    cabinetBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    cabinetBox.setColour (juce::ComboBox::textColourId, textPrimary);
    cabinetBox.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.5f));
    cabinetBox.setColour (juce::ComboBox::arrowColourId, accent);

    if (auto* parameter = apvts.getParameter (ParamIDs::model))
        cabinetBox.addItemList (parameter->getAllValueStrings(), 1);

    addAndMakeVisible (cabinetBox);
    cabinetAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::model, cabinetBox);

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
    setSize (560, 360);
    startTimerHz (10);
}

MyFirstCabinetSimAudioProcessorEditor::~MyFirstCabinetSimAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstCabinetSimAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto panel = getLocalBounds().reduced (16).withTrimmedTop (60).withTrimmedBottom (48);
    g.setColour (textSecondary.withAlpha (0.18f));
    g.fillRoundedRectangle (panel.toFloat(), 6.0f);
    g.setColour (accentDim);
    g.drawRoundedRectangle (panel.toFloat(), 6.0f, 1.0f);

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 44, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstCabinetSimAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (28));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (12);
    auto cabinetRow = area.removeFromTop (48);
    cabinetLabel.setBounds (cabinetRow.removeFromLeft (70));
    cabinetBox.setBounds (cabinetRow.removeFromLeft (220).withSizeKeepingCentre (220, 26));

    area.removeFromTop (8);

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
void MyFirstCabinetSimAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstCabinetSimAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
