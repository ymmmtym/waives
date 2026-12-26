#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop    { 0xff1c2030 };
    const juce::Colour backgroundBottom { 0xff0a0c14 };
    const juce::Colour accent           { 0xff5b8cff };
    const juce::Colour accentDim        { 0xff26345c };
    const juce::Colour textPrimary      { 0xfff0f3fa };
    const juce::Colour textSecondary    { 0xff8b93a8 };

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
        { ParamIDs::cutoff,    "CUTOFF",    "Cutoff",    "Corner of the four-pole lowpass." },
        { ParamIDs::resonance, "RESONANCE", "Resonance", "Feedback around the ladder." },
        { ParamIDs::drive,     "DRIVE",     "Drive",     "Saturation into the filter." },
        { ParamIDs::mix,       "MIX",       "Mix",       "Dry/wet blend." },
        { ParamIDs::output,    "OUTPUT",    "Output",    "Output trim." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 5,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (140).reduced (8);
    }
}

MyFirstLadderFilterAudioProcessorEditor::MyFirstLadderFilterAudioProcessorEditor (
        MyFirstLadderFilterAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 400, 1000, 700);

    titleLabel.setText ("MyFirstLadderFilter", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, textSecondary);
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

        knob.slider.onValueChange = [this] { repaint (responseArea (getLocalBounds())); };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (640, 420);
    startTimerHz (10);
}

MyFirstLadderFilterAudioProcessorEditor::~MyFirstLadderFilterAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLadderFilterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto response = responseArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (response.toFloat(), 4.0f, 1.0f);

    drawResponse (g, response.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstLadderFilterAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (140 + 8);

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
void MyFirstLadderFilterAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstLadderFilterAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstLadderFilterAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return;

    const auto cutoff = (double) knobs[0].slider.getValue();
    const auto feedback = 4.0 * (double) knobs[1].slider.getValue() * 0.01;
    const auto makeup = 1.0 + feedback;

    const auto logMin = std::log (20.0);
    const auto logMax = std::log (20000.0);
    const auto minDb = -48.0;
    const auto maxDb = 24.0;

    juce::Path curve;

    for (int x = 0; x < area.getWidth(); ++x)
    {
        const auto t = (double) x / (double) juce::jmax (1, area.getWidth() - 1);
        const auto frequency = std::exp (logMin + (logMax - logMin) * t);
        const auto ratio = frequency / juce::jmax (1.0, cutoff);

        // |(1 + j*ratio)^4 + k| for the four cascaded poles plus feedback.
        const auto a = 1.0 - ratio * ratio;
        const auto b = 2.0 * ratio;
        const auto realPart = a * a - b * b + feedback;
        const auto imaginaryPart = 2.0 * a * b;
        const auto magnitude = makeup / std::sqrt (realPart * realPart
                                                    + imaginaryPart * imaginaryPart);
        const auto db = juce::jlimit (minDb, maxDb,
                                      20.0 * std::log10 (juce::jmax (1.0e-6, magnitude)));

        const auto y = (float) (area.getBottom()
                                - (db - minDb) / (maxDb - minDb) * (double) area.getHeight());
        const auto point = juce::Point<float> ((float) (area.getX() + x), y);

        if (x == 0)
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
    }

    g.setColour (textSecondary.withAlpha (0.3f));
    const auto zeroY = (float) (area.getBottom()
                                - (0.0 - minDb) / (maxDb - minDb) * (double) area.getHeight());
    g.drawHorizontalLine ((int) zeroY, (float) area.getX(), (float) area.getRight());

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));
}
