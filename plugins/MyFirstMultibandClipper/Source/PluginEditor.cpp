#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <cmath>

namespace
{
    const juce::Colour backgroundTop   { 0xff1f1d24 };
    const juce::Colour backgroundBottom { 0xff0d0c11 };
    const juce::Colour lowAccent       { 0xffe0a03c };
    const juce::Colour midAccent       { 0xff6fbf8f };
    const juce::Colour highAccent      { 0xff8f7ce0 };
    const juce::Colour textPrimary     { 0xfff2efe9 };
    const juce::Colour textSecondary   { 0xff9a958a };
    const juce::Colour panelLine       { 0xff3a3742 };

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

    juce::Rectangle<int> ceilingArea (juce::Rectangle<int> fullBounds)
    {
        return fullBounds.reduced (16).removeFromTop (104);
    }

    float frequencyToX (double frequency, juce::Rectangle<float> area)
    {
        const auto position = std::log (frequency / lowestFrequency)
                              / std::log (highestFrequency / lowestFrequency);

        return area.getX() + (float) position * area.getWidth();
    }
}

MyFirstMultibandClipperAudioProcessorEditor::MyFirstMultibandClipperAudioProcessorEditor (
        MyFirstMultibandClipperAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 440, 1100, 780);

    const KnobSpec specs[numKnobs] = {
        { ParamIDs::lowCeiling,    "LOW CEILING",  "Peak ceiling for the low band. 0 dB skips the band.",      lowAccent },
        { ParamIDs::lowCrossover,  "LOW / MID",    "Crossover between the low and mid bands.",                 lowAccent },
        { ParamIDs::midCeiling,    "MID CEILING",  "Peak ceiling for the mid band. 0 dB skips the band.",      midAccent },
        { ParamIDs::output,        "OUTPUT",       "Output trim applied after the mix.",                       textSecondary },
        { ParamIDs::highCeiling,   "HIGH CEILING", "Peak ceiling for the high band. 0 dB skips the band.",     highAccent },
        { ParamIDs::highCrossover, "MID / HIGH",   "Crossover between the mid and high bands.",                highAccent },
        { ParamIDs::mix,           "MIX",          "Blend between the dry signal and the clipped bands.",      midAccent },
        { ParamIDs::knee,          "KNEE",         "Width of the soft shoulder below each ceiling.",           textSecondary },
    };

    titleLabel.setText ("MyFirstMultibandClipper", juce::dontSendNotification);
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

        juce::Component::SafePointer<MyFirstMultibandClipperAudioProcessorEditor> safeThis (this);
        knob.slider.onValueChange = [safeThis]
        {
            if (safeThis != nullptr)
                safeThis->repaint (ceilingArea (safeThis->getLocalBounds()));
        };
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, midAccent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (720, 500);
    startTimerHz (10);
}

MyFirstMultibandClipperAudioProcessorEditor::~MyFirstMultibandClipperAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstMultibandClipperAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    drawCeilings (g, ceilingArea (getLocalBounds()));

    g.setColour (panelLine);
    g.drawHorizontalLine (getHeight() - 40, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandClipperAudioProcessorEditor::drawCeilings (juce::Graphics& g,
                                                                juce::Rectangle<int> area) const
{
    const auto bounds = area.toFloat();

    g.setColour (juce::Colour (0xff17151c));
    g.fillRoundedRectangle (bounds, 6.0f);
    g.setColour (panelLine);
    g.drawRoundedRectangle (bounds, 6.0f, 1.0f);

    const auto plot = bounds.reduced (10.0f, 12.0f);

    const auto lowCrossover  = apvts.getRawParameterValue (ParamIDs::lowCrossover)->load();
    const auto highCrossover = apvts.getRawParameterValue (ParamIDs::highCrossover)->load();
    const auto lowCeiling    = apvts.getRawParameterValue (ParamIDs::lowCeiling)->load();
    const auto midCeiling    = apvts.getRawParameterValue (ParamIDs::midCeiling)->load();
    const auto highCeiling   = apvts.getRawParameterValue (ParamIDs::highCeiling)->load();

    const auto lowRight  = frequencyToX (lowCrossover, plot);
    const auto midRight  = frequencyToX (juce::jmax (highCrossover, lowCrossover * 1.2f), plot);

    struct Band
    {
        float left, right, ceiling;
        juce::Colour colour;
        const char* name;
    };

    const Band bands[] = {
        { plot.getX(), lowRight, lowCeiling,  lowAccent,  "LOW" },
        { lowRight,    midRight, midCeiling,  midAccent,  "MID" },
        { midRight,    plot.getRight(), highCeiling, highAccent, "HIGH" },
    };

    for (const auto& band : bands)
    {
        juce::Rectangle<float> bandRect (band.left, plot.getY(),
                                         juce::jmax (2.0f, band.right - band.left),
                                         plot.getHeight());

        g.setColour (band.colour.withAlpha (0.10f));
        g.fillRect (bandRect);

        // 0 dB is drawn at the top edge: it means the band is not clipped.
        const auto normalised = juce::jlimit (0.0f, 1.0f, (band.ceiling + 24.0f) / 24.0f);
        const auto lineY = plot.getBottom() - normalised * plot.getHeight();

        g.setColour (band.colour.withAlpha (band.ceiling > -0.05f ? 0.35f : 0.95f));
        g.drawHorizontalLine ((int) lineY, bandRect.getX() + 2.0f, bandRect.getRight() - 2.0f);

        g.setColour (textSecondary);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (band.name, bandRect.reduced (6.0f, 0.0f), juce::Justification::topLeft, false);
    }
}

void MyFirstMultibandClipperAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (16);

    auto header = bounds.removeFromTop (54);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    bounds.removeFromTop (ceilingArea (getLocalBounds()).getHeight() + 8);

    auto footer = bounds.removeFromBottom (34);
    bypassButton.setBounds (footer.removeFromLeft (110).withSizeKeepingCentre (100, 26));

    constexpr int knobsPerRow = 4;
    const auto rowHeight = juce::jmin (124, bounds.getHeight() / 2);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto row  = (int) (index / (size_t) knobsPerRow);
        const auto column = (int) (index % (size_t) knobsPerRow);

        auto cell = bounds.withY (bounds.getY() + row * rowHeight).withHeight (rowHeight);

        const auto cellWidth = cell.getWidth() / knobsPerRow;
        auto knobBounds = cell.withX (bounds.getX() + column * cellWidth)
                              .withWidth (cellWidth)
                              .reduced (6, 2);

        auto& knob = knobs[index];
        knob.label.setBounds (knobBounds.removeFromTop (16));
        knob.slider.setBounds (knobBounds);
    }
}

void MyFirstMultibandClipperAudioProcessorEditor::timerCallback()
{
    updateInfoLabel();
}

void MyFirstMultibandClipperAudioProcessorEditor::updateInfoLabel()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto rateText = sampleRate > 0.0
                              ? juce::String (sampleRate / 1000.0, 1) + " kHz"
                              : juce::String ("--");

    infoLabel.setText ("3-band soft clipper  /  LR4 split  /  zero latency  /  " + rateText,
                       juce::dontSendNotification);
}
