#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff2a1f14 };
    const juce::Colour backgroundBottom { 0xff120c08 };
    const juce::Colour accent           { 0xffe8a33d };
    const juce::Colour accentDim        { 0xff7a5525 };
    const juce::Colour textPrimary      { 0xfff7ecdd };
    const juce::Colour textSecondary    { 0xffb09a80 };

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
        { ParamIDs::drive,  "DRIVE",    "Drive",    "How hard the signal is pushed into the fold." },
        { ParamIDs::bias,   "SYMMETRY", "Symmetry", "Offsets the fold, adding even harmonics." },
        { ParamIDs::output, "OUTPUT",   "Output",   "Post-fold level trim." },
        { ParamIDs::mix,    "MIX",      "Mix",      "Blend between dry input and folded signal." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 4,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> curveArea (juce::Rectangle<int> fullBounds)
    {
        auto area = fullBounds.reduced (16);
        return area.removeFromBottom (96).removeFromLeft (220);
    }
}

MyFirstWavefolderAudioProcessorEditor::MyFirstWavefolderAudioProcessorEditor (
        MyFirstWavefolderAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 400, 1200, 800);

    titleLabel.setText ("MyFirstWavefolder", juce::dontSendNotification);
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

    curveLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    curveLabel.setColour (juce::Label::textColourId, textSecondary);
    curveLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (curveLabel);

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

MyFirstWavefolderAudioProcessorEditor::~MyFirstWavefolderAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstWavefolderAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto area = curveArea (getLocalBounds());
    area.removeFromTop (14);

    g.setColour (textSecondary.withAlpha (0.35f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    drawTransferCurve (g, area.reduced (2));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 112, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstWavefolderAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (96);
    auto curveColumn = footer.removeFromLeft (220);
    curveLabel.setBounds (curveColumn.removeFromTop (16));
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    infoLabel.setBounds (area.removeFromTop (22));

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
void MyFirstWavefolderAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
    repaint (curveArea (getLocalBounds()));
}

void MyFirstWavefolderAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                                 + "ADAA fold"
                           : "not prepared",
                       juce::dontSendNotification);

    curveLabel.setText ("TRANSFER  drive "
                            + juce::String (processorRef.getDriveGain(), 2) + "x",
                        juce::dontSendNotification);
}

void MyFirstWavefolderAudioProcessorEditor::drawTransferCurve (juce::Graphics& g,
                                                               juce::Rectangle<int> area) const
{
    if (area.getWidth() < 4 || area.getHeight() < 4)
        return;

    const auto drive = processorRef.getDriveGain();
    const auto bias = processorRef.getBias();

    const auto plot = area.toFloat().reduced (4.0f);
    const auto centreY = plot.getCentreY();

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawHorizontalLine ((int) centreY, plot.getX(), plot.getRight());
    g.drawVerticalLine ((int) plot.getCentreX(), plot.getY(), plot.getBottom());

    juce::Path curve;
    bool started = false;

    for (int x = 0; x <= (int) plot.getWidth(); ++x)
    {
        const auto input = -1.0f + 2.0f * (float) x / plot.getWidth();
        const auto folded = juce::jlimit (-1.0f, 1.0f,
                                          MyFirstWavefolderAudioProcessor::foldShape (
                                              drive * (input + bias)));

        const auto point = juce::Point<float> (plot.getX() + (float) x,
                                               centreY - folded * plot.getHeight() * 0.45f);

        if (! started)
        {
            curve.startNewSubPath (point);
            started = true;
        }
        else
        {
            curve.lineTo (point);
        }
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (1.6f));
}
