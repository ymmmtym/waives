#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff202a26 };
    const juce::Colour backgroundBottom { 0xff0d1210 };
    const juce::Colour accent           { 0xff4fbf8f };
    const juce::Colour accentDim        { 0xff2c5a48 };
    const juce::Colour textPrimary      { 0xffeff5f1 };
    const juce::Colour textSecondary    { 0xff8fa39a };

    void styleKnobLabel (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        label.setColour (juce::Label::textColourId, textSecondary);
        label.setJustificationType (juce::Justification::centred);
    }

    void styleRotary (juce::Slider& slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 78, 16);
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
        const char* description;
    };

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::lowGain,  "LOW GAIN",  "Low shelf gain." },
        { ParamIDs::lowFreq,  "LOW FREQ",  "Low shelf corner." },
        { ParamIDs::bellGain, "BELL GAIN", "Bell band gain." },
        { ParamIDs::bellFreq, "BELL FREQ", "Bell band centre." },
        { ParamIDs::bellQ,    "BELL Q",    "Bell band width." },
        { ParamIDs::highGain, "HIGH GAIN", "High shelf gain." },
        { ParamIDs::highFreq, "HIGH FREQ", "High shelf corner." },
        { ParamIDs::output,   "OUTPUT",    "Output trim." },
    };

    static_assert (sizeof (knobSpecs) / sizeof (knobSpecs[0]) == 8,
                   "the knob list and the attachments must stay the same length");

    juce::Rectangle<int> responseArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }
}

MyFirstLinearPhaseEQAudioProcessorEditor::MyFirstLinearPhaseEQAudioProcessorEditor (
        MyFirstLinearPhaseEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (600, 420, 1100, 800);

    titleLabel.setText ("MyFirstLinearPhaseEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.9f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.label);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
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

    setSize (600, 420);
    startTimerHz (10);
}

MyFirstLinearPhaseEQAudioProcessorEditor::~MyFirstLinearPhaseEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLinearPhaseEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto response = responseArea (getLocalBounds());
    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (response.toFloat(), 4.0f, 1.0f);
    g.drawHorizontalLine (response.getCentreY(), (float) response.getX(),
                          (float) response.getRight());

    drawResponse (g, response.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstLinearPhaseEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (150 + 8);

    constexpr int columns = 4;
    const auto rowHeight = area.getHeight() / 2;

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * (area.getWidth() / columns),
                                          area.getY() + row * rowHeight,
                                          area.getWidth() / columns, rowHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (14));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstLinearPhaseEQAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                                 + juce::String (MyFirstLinearPhaseEQAudioProcessor::latencySamples())
                                 + " samples latency"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstLinearPhaseEQAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                            juce::Rectangle<int> area) const
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto rate = sampleRate > 0.0 ? sampleRate : 48000.0;

    const auto lowGain  = (float) knobs[0].slider.getValue();
    const auto lowFreq  = (float) knobs[1].slider.getValue();
    const auto bellGain = (float) knobs[2].slider.getValue();
    const auto bellFreq = (float) knobs[3].slider.getValue();
    const auto bellQ    = (float) knobs[4].slider.getValue();
    const auto highGain = (float) knobs[5].slider.getValue();
    const auto highFreq = (float) knobs[6].slider.getValue();

    constexpr double minimumFrequency = 20.0;
    constexpr double maximumFrequency = 20000.0;
    constexpr double rangeDb = 20.0;

    const auto centreY = (float) area.getCentreY();
    const auto scaleY = (float) area.getHeight() * 0.5f / (float) rangeDb;

    juce::Path curve;

    for (int pixel = 0; pixel < area.getWidth(); ++pixel)
    {
        const auto proportion = (double) pixel / (double) juce::jmax (1, area.getWidth() - 1);
        const auto frequency = minimumFrequency * std::pow (maximumFrequency / minimumFrequency,
                                                            proportion);
        const auto db = MyFirstLinearPhaseEQAudioProcessor::responseDb (
            (float) frequency, lowGain, lowFreq, bellGain, bellFreq, bellQ, highGain, highFreq,
            rate);

        const auto x = (float) (area.getX() + pixel);
        const auto y = centreY - juce::jlimit (-rangeDb, rangeDb, (double) db) * scaleY;

        if (pixel == 0)
            curve.startNewSubPath (x, (float) y);
        else
            curve.lineTo (x, (float) y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", area.removeFromBottom (14), juce::Justification::centredLeft);
    g.drawText ("20 kHz", area, juce::Justification::centredRight);
}
