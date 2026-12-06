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

    void styleComboBox (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
        box.setColour (juce::ComboBox::outlineColourId, accentDim);
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::arrowColourId, accent);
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
        { ParamIDs::rate,   "RATE",   "Rate",   "Free-running LFO speed. Ignored while tempo sync is on." },
        { ParamIDs::depth,  "DEPTH",  "Depth",  "How far the pan moves. 0 % leaves the signal untouched." },
        { ParamIDs::centre, "CENTER", "Center", "Static pan position the LFO sweeps around. 0 % is dead centre." },
        { ParamIDs::mix,    "MIX",    "Mix",    "Blend between dry input and panned signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");
}

MyFirstAutoPanAudioProcessorEditor::MyFirstAutoPanAudioProcessorEditor (MyFirstAutoPanAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (620, 360, 1100, 700);

    titleLabel.setText ("MyFirstAutoPan", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    statusLabel.setText ("Stereo auto-pan, free or tempo-locked", juce::dontSendNotification);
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

    styleKnobLabel (divisionLabel, "DIVISION");
    styleKnobLabel (shapeLabel, "SHAPE");
    addAndMakeVisible (divisionLabel);
    addAndMakeVisible (shapeLabel);

    styleComboBox (divisionBox);
    styleComboBox (shapeBox);
    divisionBox.setComponentID ("divisionBox");
    shapeBox.setComponentID ("shapeBox");
    divisionBox.setTooltip ("Cycle length in beats while tempo sync is on.");
    shapeBox.setTooltip ("LFO waveform.");
    addAndMakeVisible (divisionBox);
    addAndMakeVisible (shapeBox);

    divisionAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::division, divisionBox);
    shapeAttachment    = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::shape, shapeBox);

    styleToggle (syncButton);
    styleToggle (bypassButton);
    syncButton.setComponentID ("syncButton");
    bypassButton.setComponentID ("bypassButton");
    syncButton.setTooltip ("Lock the LFO to the host tempo instead of the rate knob.");
    addAndMakeVisible (syncButton);
    addAndMakeVisible (bypassButton);

    syncAttachment   = std::make_unique<ButtonAttachment> (apvts, ParamIDs::sync, syncButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 380);
    startTimerHz (4);
}

MyFirstAutoPanAudioProcessorEditor::~MyFirstAutoPanAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoPanAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 90, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoPanAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (74);
    infoLabel.setBounds (area.removeFromTop (22));

    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(), cellWidth, area.getHeight()).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    auto row = footer.removeFromTop (30).reduced (0, 3);

    syncButton.setBounds (row.removeFromLeft (120));
    divisionLabel.setBounds (row.removeFromLeft (58));
    divisionBox.setBounds (row.removeFromLeft (74));
    row.removeFromLeft (14);
    shapeLabel.setBounds (row.removeFromLeft (46));
    shapeBox.setBounds (row.removeFromLeft (90));
    bypassButton.setBounds (row.removeFromRight (110));
}

//==============================================================================
void MyFirstAutoPanAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstAutoPanAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    if (sampleRate <= 0.0)
    {
        infoLabel.setText ("not prepared", juce::dontSendNotification);
        return;
    }

    infoLabel.setText ("LFO " + juce::String (processorRef.getCurrentLfoFrequency(), 2) + " Hz  |  "
                           + juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                           + juce::String (processorRef.getCurrentBlockSize()) + " samples",
                       juce::dontSendNotification);
}
