#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2430 };
    const juce::Colour backgroundBottom { 0xff0a0f16 };
    const juce::Colour accent           { 0xff7ad0a8 };
    const juce::Colour accentDim        { 0xff2f6350 };
    const juce::Colour textPrimary      { 0xffe9f3f7 };
    const juce::Colour textSecondary    { 0xff8fa3ae };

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

    void styleStepSlider (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::LinearVertical);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setColour (juce::Slider::trackColourId, accentDim);
        slider.setColour (juce::Slider::backgroundColourId, textSecondary.withAlpha (0.12f));
        slider.setColour (juce::Slider::thumbColourId, accent);
    }

    void styleComboBox (juce::ComboBox& box)
    {
        box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff131c25));
        box.setColour (juce::ComboBox::textColourId, textPrimary);
        box.setColour (juce::ComboBox::outlineColourId, textSecondary.withAlpha (0.4f));
        box.setColour (juce::ComboBox::arrowColourId, accent);
    }

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::resonance, "RESONANCE", "Resonance", "Sharpness of the filter corner." },
        { ParamIDs::glide,     "GLIDE",     "Glide",     "How quickly the cutoff travels between steps." },
        { ParamIDs::drive,     "DRIVE",     "Drive",     "Soft saturation after the filter." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Blend between dry input and filtered signal." },
        { ParamIDs::output,    "OUTPUT",    "Output",    "Gain of the filtered signal." },
    };

    struct ChoiceSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    constexpr ChoiceSpec choiceSpecs[] = {
        { ParamIDs::rate,  "RATE",  "Rate",  "Note value of one step." },
        { ParamIDs::steps, "STEPS", "Steps", "How many steps the pattern loops over." },
        { ParamIDs::mode,  "MODE",  "Mode",  "Filter response." },
    };

    constexpr int knobCount = (int) (sizeof (knobSpecs) / sizeof (knobSpecs[0]));
    constexpr int choiceCount = (int) (sizeof (choiceSpecs) / sizeof (choiceSpecs[0]));

    static_assert (knobCount == 5, "the knob list and the attachments must stay the same length");
    static_assert (choiceCount == 3, "the choice list and the attachments must stay the same length");
}

MyFirstFilterSequencerAudioProcessorEditor::MyFirstFilterSequencerAudioProcessorEditor (
    MyFirstFilterSequencerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (720, 420, 1200, 760);

    titleLabel.setText ("MyFirstFilterSequencer", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    for (int index = 0; index < choiceCount; ++index)
    {
        auto& choice = choices[(size_t) index];
        const auto& spec = choiceSpecs[index];

        styleLabel (choice.label, spec.label);
        styleComboBox (choice.box);

        choice.box.setComponentID (juce::String (spec.parameterID) + "Box");
        choice.box.setTitle (spec.title);
        choice.box.setDescription (spec.description);
        choice.box.setTooltip (spec.description);

        addAndMakeVisible (choice.label);
        addAndMakeVisible (choice.box);

        choiceAttachments[(size_t) index] =
            std::make_unique<ComboBoxAttachment> (apvts, spec.parameterID, choice.box);
    }

    for (int index = 0; index < knobCount; ++index)
    {
        auto& knob = knobs[(size_t) index];
        const auto& spec = knobSpecs[index];

        styleLabel (knob.label, spec.label);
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

        knobAttachments[(size_t) index] =
            std::make_unique<SliderAttachment> (apvts, spec.parameterID, knob.slider);
    }

    for (int index = 0; index < ParamIDs::maxSteps; ++index)
    {
        auto& slider = stepSliders[(size_t) index];
        auto& label = stepLabels[(size_t) index];
        const auto id = ParamIDs::stepID (index);
        const auto description = "Cutoff of step " + juce::String (index + 1) + ".";

        styleStepSlider (slider);
        slider.setComponentID (id + "Slider");
        slider.setTitle ("Step " + juce::String (index + 1));
        slider.setDescription (description);
        slider.setTooltip (description);
        slider.setWantsKeyboardFocus (true);

        if (auto* parameter = apvts.getParameter (id))
            slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        styleLabel (label, juce::String (index + 1));

        addAndMakeVisible (label);
        addAndMakeVisible (slider);

        stepAttachments[(size_t) index] =
            std::make_unique<SliderAttachment> (apvts, id, slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    refreshStatus();
    startTimerHz (12);

    setSize (760, 470);
}

MyFirstFilterSequencerAudioProcessorEditor::~MyFirstFilterSequencerAudioProcessorEditor()
{
    stopTimer();
}

void MyFirstFilterSequencerAudioProcessorEditor::timerCallback()
{
    refreshStatus();

    // Repaint only when the pattern moves on, so the highlight is not redrawn
    // twelve times a second for nothing.
    const auto step = processorRef.getActiveStep();

    if (step != paintedStep)
    {
        paintedStep = step;
        repaint();
    }
}

void MyFirstFilterSequencerAudioProcessorEditor::refreshStatus()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto status = sampleRate > 0.0
                            ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                  + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  step "
                                  + juce::String (processorRef.getActiveStep() + 1)
                            : juce::String ("not prepared");

    if (statusLabel.getText() != status)
        statusLabel.setText (status, juce::dontSendNotification);
}

//==============================================================================
void MyFirstFilterSequencerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    // The running step is drawn over the slider rather than by recolouring it,
    // so the highlight never fights the slider's own look-and-feel.
    if (juce::isPositiveAndBelow (paintedStep, ParamIDs::maxSteps))
    {
        const auto bounds = stepSliders[(size_t) paintedStep].getBounds().toFloat().expanded (2.0f);

        g.setColour (accent.withAlpha (0.18f));
        g.fillRoundedRectangle (bounds, 4.0f);
        g.setColour (accent);
        g.drawRoundedRectangle (bounds, 4.0f, 1.2f);
    }

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 62, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstFilterSequencerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto choiceRow = area.removeFromTop (52);
    const auto choiceWidth = choiceRow.getWidth() / choiceCount;

    for (int index = 0; index < choiceCount; ++index)
    {
        auto cell = juce::Rectangle<int> (choiceRow.getX() + index * choiceWidth,
                                          choiceRow.getY(), choiceWidth, choiceRow.getHeight())
                        .reduced (8, 0);

        choices[(size_t) index].label.setBounds (cell.removeFromTop (16));
        choices[(size_t) index].box.setBounds (cell.removeFromTop (26));
    }

    auto knobRow = area.removeFromBottom (110);
    const auto knobWidth = knobRow.getWidth() / knobCount;

    for (int index = 0; index < knobCount; ++index)
    {
        auto cell = juce::Rectangle<int> (knobRow.getX() + index * knobWidth,
                                          knobRow.getY(), knobWidth, knobRow.getHeight())
                        .reduced (8, 0);

        knobs[(size_t) index].label.setBounds (cell.removeFromTop (16));
        knobs[(size_t) index].slider.setBounds (cell);
    }

    area.removeFromBottom (8);

    // Two rows of eight steps: the pattern stays readable at the minimum size.
    constexpr int stepsPerRow = 8;
    const auto rows = (ParamIDs::maxSteps + stepsPerRow - 1) / stepsPerRow;
    const auto rowHeight = area.getHeight() / juce::jmax (1, rows);
    const auto cellWidth = area.getWidth() / stepsPerRow;

    for (int index = 0; index < ParamIDs::maxSteps; ++index)
    {
        const auto row = index / stepsPerRow;
        const auto column = index % stepsPerRow;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * rowHeight, cellWidth, rowHeight)
                        .reduced (4);

        stepLabels[(size_t) index].setBounds (cell.removeFromBottom (14));
        stepSliders[(size_t) index].setBounds (cell);
    }
}
