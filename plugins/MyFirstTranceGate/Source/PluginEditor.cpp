#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241b33 };
    const juce::Colour backgroundBottom { 0xff0e0b16 };
    const juce::Colour accent           { 0xffc86dd8 };
    const juce::Colour accentDim        { 0xff6c2d76 };
    const juce::Colour textPrimary      { 0xfff2eaf7 };
    const juce::Colour textSecondary    { 0xff9a8ba9 };

    void styleLabel (juce::Label& label, const juce::String& text)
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

    void styleCombo (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, accentDim.withAlpha (0.25f));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.35f));
        box.setColour (juce::ComboBox::arrowColourId, accent);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::depth, "DEPTH", "How far the gate closes on a closed step." },
        { ParamIDs::shape, "SHAPE", "Glide time for each step edge; longer is softer." },
        { ParamIDs::mix,   "MIX",   "Blend between dry input and gated signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 3,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> envelopeArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (64).removeFromLeft (260);
    }
}

MyFirstTranceGateAudioProcessorEditor::MyFirstTranceGateAudioProcessorEditor (
        MyFirstTranceGateAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 420, 1280, 800);

    titleLabel.setText ("MyFirstTranceGate", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.5f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    gainLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    gainLabel.setColour (juce::Label::textColourId, textSecondary);
    gainLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (gainLabel);

    const std::array<std::pair<Choice*, const char*>, 2> choices {{
        { &rateChoice,  ParamIDs::rate },
        { &stepsChoice, ParamIDs::steps } }};

    const std::array<const char*, 2> choiceLabels { "RATE", "STEPS" };

    for (size_t index = 0; index < choices.size(); ++index)
    {
        auto& choice = *choices[index].first;

        styleLabel (choice.label, choiceLabels[index]);
        styleCombo (choice.box);
        choice.box.setTooltip (index == 0 ? "Note division held by each step."
                                          : "How many steps the pattern loops over.");
        addAndMakeVisible (choice.label);
        addAndMakeVisible (choice.box);
    }

    rateAttachment  = std::make_unique<ComboAttachment> (apvts, ParamIDs::rate, rateChoice.box);
    stepsAttachment = std::make_unique<ComboAttachment> (apvts, ParamIDs::steps, stepsChoice.box);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTooltip (spec.description);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        knobAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                     knob.slider);
    }

    for (size_t index = 0; index < stepButtons.size(); ++index)
    {
        auto& button = stepButtons[index];
        const auto parameterId = ParamIDs::stepId ((int) index + 1);

        button.setButtonText (juce::String ((int) index + 1));
        button.setColour (juce::ToggleButton::textColourId, textPrimary);
        button.setColour (juce::ToggleButton::tickColourId, accent);
        button.setColour (juce::ToggleButton::tickDisabledColourId, accentDim);
        button.setTooltip ("Step " + juce::String ((int) index + 1) + " (open / closed)");

        addAndMakeVisible (button);
        stepAttachments[index] = std::make_unique<ButtonAttachment> (apvts, parameterId, button);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (760, 440);
    startTimerHz (30);
}

MyFirstTranceGateAudioProcessorEditor::~MyFirstTranceGateAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTranceGateAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = envelopeArea (getLocalBounds());
    area.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawEnvelope (g, area.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 82, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstTranceGateAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (66);
    auto envelopeColumn = footer.removeFromLeft (260);
    gainLabel.setBounds (envelopeColumn.removeFromTop (14));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    // Rate and steps sit next to each other above the pattern.
    auto choiceRow = area.removeFromTop (44);
    const auto choiceWidth = 96;

    auto placeChoice = [&choiceRow] (Choice& choice, int x)
    {
        auto cell = choiceRow.withX (x).withWidth (choiceWidth);
        choice.label.setBounds (cell.removeFromTop (14));
        choice.box.setBounds (cell.reduced (2, 0));
    };

    placeChoice (rateChoice, choiceRow.getX());
    placeChoice (stepsChoice, choiceRow.getX() + choiceWidth + 8);

    area.removeFromTop (6);

    // One row of sixteen step switches.
    auto stepRow = area.removeFromTop (30).reduced (2, 0);
    const auto stepWidth = juce::jmax (16, stepRow.getWidth() / (int) stepButtons.size());

    for (size_t index = 0; index < stepButtons.size(); ++index)
        stepButtons[index].setBounds (stepRow.getX() + (int) index * stepWidth,
                                      stepRow.getY(), stepWidth, stepRow.getHeight());

    area.removeFromTop (6);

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
void MyFirstTranceGateAudioProcessorEditor::timerCallback()
{
    gainDisplay += (processorRef.getCurrentGain() - gainDisplay) * 0.35f;
    stepDisplay = processorRef.getCurrentStep();

    updateInfoLabel();
    repaint (envelopeArea (getLocalBounds()));
}

void MyFirstTranceGateAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  step "
                                 + juce::String (stepDisplay + 1)
                           : "not prepared",
                       juce::dontSendNotification);

    gainLabel.setText ("GATE  " + juce::String (gainDisplay, 2),
                       juce::dontSendNotification);
}

void MyFirstTranceGateAudioProcessorEditor::drawEnvelope (juce::Graphics& g,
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
