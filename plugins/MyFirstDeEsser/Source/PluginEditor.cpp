#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff2a2230 };
    const juce::Colour backgroundBottom { 0xff120e16 };
    const juce::Colour accent           { 0xffe0a458 };
    const juce::Colour accentDim        { 0xff7a5a30 };
    const juce::Colour textPrimary      { 0xfff2ece4 };
    const juce::Colour textSecondary    { 0xff9a9086 };

    constexpr float maximumMeterDb = 24.0f;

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
        { ParamIDs::frequency, "FREQUENCY", "Frequency", "Split point between the band that is de-essed and the rest." },
        { ParamIDs::threshold, "THRESHOLD", "Threshold", "Level in the high band where reduction starts." },
        { ParamIDs::range,     "RANGE",     "Range",     "Maximum gain reduction applied to the high band." },
        { ParamIDs::attack,    "ATTACK",    "Attack",    "How quickly gain reduction reaches the target." },
        { ParamIDs::release,   "RELEASE",   "Release",   "How quickly gain returns after the sibilant passes." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and the de-essed signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 6,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (300);
    }
}

MyFirstDeEsserAudioProcessorEditor::MyFirstDeEsserAudioProcessorEditor (
        MyFirstDeEsserAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 440, 1200, 800);

    titleLabel.setText ("MyFirstDeEsser", juce::dontSendNotification);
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

    gainReductionLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    gainReductionLabel.setColour (juce::Label::textColourId, textSecondary);
    gainReductionLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (gainReductionLabel);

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

    for (auto* button : { &listenButton, &bypassButton })
    {
        button->setColour (juce::ToggleButton::textColourId, textPrimary);
        button->setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (*button);
    }

    listenButton.setTooltip ("Solo the high band the detector listens to.");
    listenButton.setTitle ("Listen");
    bypassButton.setTitle ("Bypass");

    listenAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::listen, listenButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (700, 440);
    startTimerHz (30);
}

MyFirstDeEsserAudioProcessorEditor::~MyFirstDeEsserAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstDeEsserAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (meter.toFloat(), 4.0f, 1.0f);

    drawGainReduction (g, meter.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstDeEsserAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto meterColumn = footer.removeFromLeft (300);
    gainReductionLabel.setBounds (meterColumn.removeFromTop (14));

    auto buttons = footer.removeFromRight (220);
    bypassButton.setBounds (buttons.removeFromRight (110).withSizeKeepingCentre (100, 24));
    listenButton.setBounds (buttons.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Two rows of three.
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
void MyFirstDeEsserAudioProcessorEditor::timerCallback()
{
    const auto reduction = processorRef.getGainReductionDb();
    gainReductionDisplay = juce::jmax (reduction, gainReductionDisplay * 0.82f);

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstDeEsserAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    gainReductionLabel.setText ("HIGH BAND  -" + juce::String (gainReductionDisplay, 1) + " dB",
                                juce::dontSendNotification);
}

void MyFirstDeEsserAudioProcessorEditor::drawGainReduction (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, gainReductionDisplay / maximumMeterDb);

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
