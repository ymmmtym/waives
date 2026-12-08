#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop  { 0xff1f1d24 };
    const juce::Colour backgroundBottom { 0xff0d0c11 };
    const juce::Colour lowAccent      { 0xffe0a03c };
    const juce::Colour midAccent      { 0xff6fbf8f };
    const juce::Colour highAccent     { 0xff8f7ce0 };
    const juce::Colour textPrimary    { 0xfff2efe9 };
    const juce::Colour textSecondary  { 0xff9a958a };
    const juce::Colour panelLine      { 0xff3a3742 };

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
        slider.setColour (juce::Slider::rotarySliderFillColourId, midAccent);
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
        juce::Colour accent;
    };

    constexpr int knobsPerRow = 4;

    juce::Rectangle<int> bandArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (112);
    }

    constexpr double lowestFrequency  = 20.0;
    constexpr double highestFrequency = 20000.0;
}

MyFirstMultibandSaturatorAudioProcessorEditor::MyFirstMultibandSaturatorAudioProcessorEditor (
        MyFirstMultibandSaturatorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 420, 1100, 760);

    const KnobSpec specs[numKnobs] = {
        { ParamIDs::lowDrive,      "LOW DRIVE",  "Saturation amount for the low band. 0 dB leaves the band untouched.",  lowAccent },
        { ParamIDs::lowCrossover,  "LOW / MID",  "Crossover between the low and mid bands.",                            lowAccent },
        { ParamIDs::midDrive,      "MID DRIVE",  "Saturation amount for the mid band.",                                 midAccent },
        { ParamIDs::output,        "OUTPUT",     "Output trim applied after the mix.",                                  textSecondary },
        { ParamIDs::highDrive,     "HIGH DRIVE", "Saturation amount for the high band.",                                highAccent },
        { ParamIDs::highCrossover, "MID / HIGH", "Crossover between the mid and high bands.",                           highAccent },
        { ParamIDs::mix,           "MIX",        "Blend between the dry signal and the saturated bands.",               midAccent },
    };

    titleLabel.setText ("MyFirstMultibandSaturator", juce::dontSendNotification);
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
        const auto& spec = specs[index];

        styleKnobLabel (knob.label, spec.label);
        styleRotary (knob.slider);
        knob.slider.setColour (juce::Slider::rotarySliderFillColourId, spec.accent);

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

        juce::Component::SafePointer<MyFirstMultibandSaturatorAudioProcessorEditor> safeThis (this);
        knob.slider.onValueChange = [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->repaint (bandArea (safeThis->getLocalBounds()));
        };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, midAccent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (720, 460);
    startTimerHz (10);
}

MyFirstMultibandSaturatorAudioProcessorEditor::~MyFirstMultibandSaturatorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    drawBands (g, bandArea (getLocalBounds()));

    g.setColour (panelLine);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandSaturatorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (44);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    area.removeFromTop (112 + 8);

    auto footer = area.removeFromBottom (36);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    const auto rows = (int) ((knobs.size() + (size_t) knobsPerRow - 1) / (size_t) knobsPerRow);
    const auto rowHeight = rows > 0 ? area.getHeight() / rows : area.getHeight();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % knobsPerRow;
        const auto row    = (int) index / knobsPerRow;

        auto cell = juce::Rectangle<int> (area.getX() + column * (area.getWidth() / knobsPerRow),
                                          area.getY() + row * rowHeight,
                                          area.getWidth() / knobsPerRow,
                                          rowHeight).reduced (8);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMultibandSaturatorAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}

void MyFirstMultibandSaturatorAudioProcessorEditor::drawBands (juce::Graphics& g,
                                                               juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return;

    g.setColour (textSecondary.withAlpha (0.25f));
    g.drawRoundedRectangle (area.toFloat(), 4.0f, 1.0f);

    auto strip = area.reduced (10);
    auto legend = strip.removeFromBottom (16);
    strip.removeFromBottom (4);

    const auto span = std::log (highestFrequency / lowestFrequency);

    const auto lowCrossover  = knobs[1].slider.getValue();
    const auto highCrossover = juce::jmax (knobs[5].slider.getValue(), lowCrossover * 1.5);
    const auto lowDrive      = knobs[0].slider.getValue();
    const auto midDrive      = knobs[2].slider.getValue();
    const auto highDrive     = knobs[4].slider.getValue();

    const auto positionFor = [span, strip] (double frequency)
    {
        const auto proportion = std::log (juce::jlimit (lowestFrequency, highestFrequency, frequency)
                                          / lowestFrequency) / span;
        return strip.getX() + (int) std::lround (proportion * (double) strip.getWidth());
    };

    const auto lowEnd   = positionFor (lowCrossover);
    const auto highEnd  = positionFor (highCrossover);

    const auto drawBand = [&g, strip] (int start, int end, juce::Colour colour,
                                       const juce::String& name, float driveDb)
    {
        const auto width = juce::jmax (1, end - start);
        auto band = juce::Rectangle<int> (start, strip.getY(), width, strip.getHeight());

        g.setColour (colour.withAlpha (0.18f));
        g.fillRect (band);
        g.setColour (colour.withAlpha (0.85f));
        g.drawRect (band, 1);

        g.setColour (colour);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (name, band.reduced (4), juce::Justification::centredTop, false);
        g.drawText (juce::String (driveDb, 1) + " dB", band.reduced (4),
                    juce::Justification::centredBottom, false);
    };

    drawBand (strip.getX(), lowEnd, lowAccent, "LOW", lowDrive);
    drawBand (lowEnd, highEnd, midAccent, "MID", midDrive);
    drawBand (highEnd, strip.getRight(), highAccent, "HIGH", highDrive);

    g.setColour (textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText ("20 Hz", legend, juce::Justification::centredLeft);
    g.drawText ("20 kHz", legend, juce::Justification::centredRight);
}
