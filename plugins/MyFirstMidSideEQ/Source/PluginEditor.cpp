#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff222a2c };
    const juce::Colour backgroundBottom { 0xff0d1213 };
    const juce::Colour accent           { 0xff3fb8a6 };
    const juce::Colour accentDim        { 0xff1c4f48 };
    const juce::Colour textPrimary      { 0xffeef5f3 };
    const juce::Colour textSecondary    { 0xff8fa3a0 };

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
        { ParamIDs::midLowGain,   "LOW GAIN",  "Mid Low Gain",   "Low shelf gain on the mid signal." },
        { ParamIDs::midLowFreq,   "LOW FREQ",  "Mid Low Freq",   "Low shelf corner on the mid signal." },
        { ParamIDs::midHighGain,  "HIGH GAIN", "Mid High Gain",  "High shelf gain on the mid signal." },
        { ParamIDs::midHighFreq,  "HIGH FREQ", "Mid High Freq",  "High shelf corner on the mid signal." },
        { ParamIDs::sideLowGain,  "LOW GAIN",  "Side Low Gain",  "Low shelf gain on the side signal." },
        { ParamIDs::sideLowFreq,  "LOW FREQ",  "Side Low Freq",  "Low shelf corner on the side signal." },
        { ParamIDs::sideHighGain, "HIGH GAIN", "Side High Gain", "High shelf gain on the side signal." },
        { ParamIDs::sideHighFreq, "HIGH FREQ", "Side High Freq", "High shelf corner on the side signal." },
        { ParamIDs::output,       "OUTPUT",    "Output",         "Output trim, applied after the decode." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 9,
                   "the knob list and the attachments must stay the same length");

    constexpr int sectionWidth = 58;
}

MyFirstMidSideEQAudioProcessorEditor::MyFirstMidSideEQAudioProcessorEditor (
        MyFirstMidSideEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 460, 1200, 800);

    titleLabel.setText ("MyFirstMidSideEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    const char* sectionNames[] = { "MID", "SIDE" };

    for (size_t index = 0; index < sectionLabels.size(); ++index)
    {
        auto& label = sectionLabels[index];
        label.setText (sectionNames[index], juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, accent);
        label.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (label);
    }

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
    setSize (760, 520);
    startTimerHz (10);
}

MyFirstMidSideEQAudioProcessorEditor::~MyFirstMidSideEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMidSideEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    // A divider between the mid and side rows, and above the footer.
    g.setColour (textSecondary.withAlpha (0.15f));

    const auto body = getLocalBounds().reduced (16).withTrimmedTop (44).withTrimmedBottom (60);
    const auto rowHeight = body.getHeight() / 2;

    g.drawHorizontalLine (body.getY() + rowHeight, (float) body.getX(), (float) body.getRight());
    g.drawHorizontalLine (body.getBottom() + 8, (float) body.getX(), (float) body.getRight());

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 12, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMidSideEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (60);
    footer.removeFromTop (12);

    auto outputCell = footer.removeFromLeft (120).reduced (8, 0);
    knobs[8].label.setBounds (outputCell.removeFromTop (16));
    knobs[8].slider.setBounds (outputCell);

    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto rowHeight = area.getHeight() / 2;

    for (size_t row = 0; row < 2; ++row)
    {
        auto rowArea = area.removeFromTop (rowHeight);

        sectionLabels[row].setBounds (rowArea.removeFromLeft (sectionWidth));

        const auto cellWidth = rowArea.getWidth() / 4;

        for (size_t column = 0; column < 4; ++column)
        {
            const auto index = row * 4 + column;

            auto cell = juce::Rectangle<int> (rowArea.getX() + (int) column * cellWidth,
                                              rowArea.getY(), cellWidth, rowArea.getHeight())
                            .reduced (8);

            knobs[index].label.setBounds (cell.removeFromTop (16));
            knobs[index].slider.setBounds (cell);
        }
    }
}

//==============================================================================
void MyFirstMidSideEQAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMidSideEQAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
