#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241d2e };
    const juce::Colour backgroundBottom { 0xff110d16 };
    const juce::Colour accent           { 0xffc99bff };
    const juce::Colour accentDim        { 0xff6b4f8c };
    const juce::Colour textPrimary      { 0xffeee8f5 };
    const juce::Colour textSecondary    { 0xff9a8fae };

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
        { ParamIDs::cutoff,     "CUTOFF",     "Cutoff",     "Filter frequency before modulation." },
        { ParamIDs::resonance,  "RESONANCE",  "Resonance",  "Emphasis around the cutoff." },
        { ParamIDs::envAmount,  "ENV",        "Env Amount", "How far the envelope opens or closes the filter." },
        { ParamIDs::envAttack,  "ENV ATK",    "Env Attack", "How quickly the envelope follows a rising signal." },
        { ParamIDs::envRelease, "ENV REL",    "Env Release", "How quickly the envelope falls back." },
        { ParamIDs::lfoRate,    "LFO RATE",   "LFO Rate",   "Speed of the modulation LFO." },
        { ParamIDs::lfoDepth,   "LFO DEPTH",  "LFO Depth",  "How far the LFO swings the cutoff." },
        { ParamIDs::mix,        "MIX",        "Mix",        "Blend between dry input and filtered signal." },
        { ParamIDs::output,     "OUTPUT",     "Output",     "Output gain of the filtered path." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 9,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> meterArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (300);
    }
}

MyFirstAutoFilterAudioProcessorEditor::MyFirstAutoFilterAudioProcessorEditor (
        MyFirstAutoFilterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (700, 460, 1200, 820);

    titleLabel.setText ("MyFirstAutoFilter", juce::dontSendNotification);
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

    envelopeLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    envelopeLabel.setColour (juce::Label::textColourId, textSecondary);
    envelopeLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (envelopeLabel);

    styleKnobLabel (typeLabel, "TYPE");
    addAndMakeVisible (typeLabel);

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::filterType)))
        typeBox.addItemList (choice->choices, 1);

    typeBox.setComponentID ("filterTypeBox");
    typeBox.setTooltip ("Filter shape: low pass, band pass or high pass.");
    typeBox.setTitle ("Type");
    typeBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    typeBox.setColour (juce::ComboBox::textColourId, textPrimary);
    typeBox.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.35f));
    typeBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (typeBox);

    typeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::filterType, typeBox);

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
    setSize (700, 460);
    startTimerHz (30);
}

MyFirstAutoFilterAudioProcessorEditor::~MyFirstAutoFilterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstAutoFilterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto meter = meterArea (getLocalBounds());
    meter.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (meter.toFloat(), 4.0f, 1.0f);

    drawEnvelope (g, meter.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstAutoFilterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    auto titleArea = header.removeFromLeft (juce::jmax (200, header.getWidth() - 260));
    titleLabel.setBounds (titleArea.removeFromTop (30));
    statusLabel.setBounds (titleArea);

    auto controls = header.removeFromRight (240);
    typeLabel.setBounds (controls.removeFromTop (18).removeFromLeft (50));
    typeBox.setBounds (controls.removeFromTop (24));

    auto footer = area.removeFromBottom (66);
    auto meterColumn = footer.removeFromLeft (300);
    envelopeLabel.setBounds (meterColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

    // Five columns, with the remaining knobs on the second row.
    constexpr int columns = 5;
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
void MyFirstAutoFilterAudioProcessorEditor::timerCallback()
{
    const auto level = processorRef.getEnvelopeLevel();
    envelopeDisplay = juce::jmax (level, envelopeDisplay * 0.82f);

    updateInfoLabel();
    repaint (meterArea (getLocalBounds()));
}

void MyFirstAutoFilterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    envelopeLabel.setText ("ENVELOPE  " + juce::String (envelopeDisplay * 100.0f, 0) + " %",
                           juce::dontSendNotification);
}

void MyFirstAutoFilterAudioProcessorEditor::drawEnvelope (juce::Graphics& g,
                                                          juce::Rectangle<int> area) const
{
    const auto proportion = juce::jlimit (0.0f, 1.0f, envelopeDisplay);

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
