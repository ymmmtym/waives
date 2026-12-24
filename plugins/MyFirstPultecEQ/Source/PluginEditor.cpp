#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff2a2622 };
    const juce::Colour backgroundBottom { 0xff12100e };
    const juce::Colour accent           { 0xffd9a441 };
    const juce::Colour accentDim        { 0xff6b5124 };
    const juce::Colour textPrimary      { 0xfff3eee2 };
    const juce::Colour textSecondary    { 0xff9c9484 };

    constexpr float curveRangeDb = 18.0f;
    constexpr double lowestFrequency  = 20.0;
    constexpr double highestFrequency = 20000.0;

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
        { ParamIDs::lowBoostGain,      "LOW BOOST",  "Low boost",      "Shelf boost below the low corner." },
        { ParamIDs::lowBoostFrequency, "BOOST FREQ", "Low boost freq", "Corner of the low boost." },
        { ParamIDs::lowCutGain,        "LOW ATTEN",  "Low attenuate",  "Gentle shelf cut sharing the low corner; with the boost it leaves a dip above it." },
        { ParamIDs::lowCutFrequency,   "ATTEN FREQ", "Low atten freq", "Corner of the low attenuation." },
        { ParamIDs::highBoostGain,     "HIGH BOOST", "High boost",     "Shelf boost above the high corner." },
        { ParamIDs::highBoostFrequency,"BOOST FREQ", "High boost freq","Corner of the high boost." },
        { ParamIDs::highBandwidth,     "BANDWIDTH",  "Bandwidth",      "Wide (0) to narrow (10) high boost shelf." },
        { ParamIDs::highCutGain,       "HIGH ATTEN", "High attenuate", "Shelf cut above the high attenuation corner." },
        { ParamIDs::highCutFrequency,  "ATTEN FREQ", "High atten freq","Corner of the high attenuation." },
        { ParamIDs::drive,             "DRIVE",      "Drive",          "Output tube stage saturation." },
        { ParamIDs::output,            "OUTPUT",     "Output",         "Output trim." },
    };

    constexpr int numKnobs = (int) (sizeof (knobSpecs) / sizeof (knobSpecs[0]));

    juce::Rectangle<int> curveArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (150).reduced (8);
    }

    float frequencyToX (double frequency, juce::Rectangle<int> area)
    {
        const auto position = std::log (frequency / lowestFrequency)
                              / std::log (highestFrequency / lowestFrequency);
        return (float) area.getX() + (float) area.getWidth() * (float) position;
    }
}

MyFirstPultecEQAudioProcessorEditor::MyFirstPultecEQAudioProcessorEditor (
        MyFirstPultecEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (760, 540, 1200, 900);

    titleLabel.setText ("MyFirstPultecEQ", juce::dontSendNotification);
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

        knob.slider.onValueChange = [this] { repaint (curveArea (getLocalBounds())); };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (900, 620);
    startTimerHz (10);
}

MyFirstPultecEQAudioProcessorEditor::~MyFirstPultecEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstPultecEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    auto curve = curveArea (getLocalBounds());

    g.setColour (textSecondary.withAlpha (0.22f));
    g.drawRoundedRectangle (curve.toFloat(), 4.0f, 1.0f);
    g.drawHorizontalLine (curve.getCentreY(), (float) curve.getX(), (float) curve.getRight());

    drawResponse (g, curve.reduced (8));

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstPultecEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    area.removeFromTop (150 + 8);

    // Four columns of three: low band, high band, then drive and output.
    constexpr int columns = 4;
    constexpr int rows = 3;

    const auto cellWidth  = area.getWidth() / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (int index = 0; index < numKnobs; ++index)
    {
        const auto column = index % columns;
        const auto row = index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (8);

        knobs[(size_t) index].label.setBounds (cell.removeFromTop (16));
        knobs[(size_t) index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstPultecEQAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstPultecEQAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstPultecEQAudioProcessorEditor::drawResponse (juce::Graphics& g,
                                                        juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 2 || area.getHeight() <= 2)
        return;

    // Decade grid so the curve can be read without a separate scale.
    for (const auto frequency : { 100.0, 1000.0, 10000.0 })
    {
        const auto x = frequencyToX (frequency, area);

        g.setColour (textSecondary.withAlpha (0.12f));
        g.drawVerticalLine ((int) x, (float) area.getY(), (float) area.getBottom());
    }

    const auto scale = (float) area.getHeight() * 0.5f / curveRangeDb;

    juce::Path curve;
    const auto steps = juce::jmax (2, area.getWidth());

    for (int step = 0; step < steps; ++step)
    {
        const auto position = (double) step / (double) (steps - 1);
        const auto frequency = lowestFrequency
                               * std::pow (highestFrequency / lowestFrequency, position);
        const auto db = juce::jlimit (-curveRangeDb, curveRangeDb,
                                      processorRef.getResponseDb (frequency));

        const auto x = (float) area.getX() + (float) position * (float) area.getWidth();
        const auto y = (float) area.getCentreY() - db * scale;

        if (step == 0)
            curve.startNewSubPath (x, y);
        else
            curve.lineTo (x, y);
    }

    g.setColour (accent);
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    auto labels = area.removeFromBottom (14);

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", labels, juce::Justification::centredLeft);
    g.drawText ("1 kHz", labels, juce::Justification::centred);
    g.drawText ("20 kHz", labels, juce::Justification::centredRight);
}
