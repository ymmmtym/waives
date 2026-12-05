#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2b33 };
    const juce::Colour backgroundBottom { 0xff0b1116 };
    const juce::Colour accent           { 0xff54c8d8 };
    const juce::Colour accentDim        { 0xff2d6c76 };
    const juce::Colour textPrimary      { 0xffeaf5f7 };
    const juce::Colour textSecondary    { 0xff8ba3a9 };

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
        { ParamIDs::rate,   "RATE",   "Rate",   "Speed of the amplitude modulation." },
        { ParamIDs::depth,  "DEPTH",  "Depth",  "How far the gain falls at the bottom of the cycle." },
        { ParamIDs::stereo, "STEREO", "Stereo", "Phase offset between left and right; 180 is auto-pan." },
        { ParamIDs::mix,    "MIX",    "Mix",    "Blend between dry input and modulated signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> lfoArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (260);
    }
}

MyFirstTremoloAudioProcessorEditor::MyFirstTremoloAudioProcessorEditor (
        MyFirstTremoloAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1200, 800);

    titleLabel.setText ("MyFirstTremolo", juce::dontSendNotification);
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

    gainLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    gainLabel.setColour (juce::Label::textColourId, textSecondary);
    gainLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (gainLabel);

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
    startTimerHz (30);
}

MyFirstTremoloAudioProcessorEditor::~MyFirstTremoloAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTremoloAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = lfoArea (getLocalBounds());
    area.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawLfo (g, area.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstTremoloAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto lfoColumn = footer.removeFromLeft (260);
    gainLabel.setBounds (lfoColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // One row of four knobs.
    const auto cellWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (area.getX() + (int) index * cellWidth,
                                          area.getY(),
                                          cellWidth,
                                          area.getHeight()).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstTremoloAudioProcessorEditor::timerCallback()
{
    const auto gain = processorRef.getCurrentGain();
    gainDisplay += (gain - gainDisplay) * 0.35f;

    updateInfoLabel();
    repaint (lfoArea (getLocalBounds()));
}

void MyFirstTremoloAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    gainLabel.setText ("GAIN  " + juce::String (gainDisplay, 2),
                       juce::dontSendNotification);
}

void MyFirstTremoloAudioProcessorEditor::drawLfo (juce::Graphics& g,
                                                  juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, gainDisplay);

    g.setColour (accentDim.withAlpha (0.4f));
    g.fillRoundedRectangle (area.toFloat(), 3.0f);

    if (proportion > 0.0f)
    {
        auto filled = area.toFloat();
        filled.setWidth (filled.getWidth() * proportion);
        g.setColour (accent);
        g.fillRoundedRectangle (filled, 3.0f);
    }
}
