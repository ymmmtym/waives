#include "PluginEditor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1b2333 };
    const juce::Colour backgroundBottom { 0xff0c1017 };
    const juce::Colour accent           { 0xff5ab0d8 };
    const juce::Colour accentDim        { 0xff2f6277 };
    const juce::Colour textPrimary      { 0xffeef0f4 };
    const juce::Colour textSecondary    { 0xff8d95a3 };

    constexpr float maximumMeterDb = 24.0f;

    constexpr int minimumWidth  = 760;
    constexpr int minimumHeight = 500;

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

    constexpr KnobSpec globalSpecs[] = {
        { ParamIDs::threshold, "THRESHOLD", "Threshold",
          "Key level inside a band where that band starts to carve." },
        { ParamIDs::attack,    "ATTACK",    "Attack",
          "How quickly a band reaches its new carve depth." },
        { ParamIDs::release,   "RELEASE",   "Release",
          "How quickly a band comes back after the key falls." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "Blend between the untouched and the carved signal." },
        { ParamIDs::output,    "OUTPUT",    "Output",
          "Gain applied after carving." },
    };

    static_assert (sizeof (globalSpecs) / sizeof (globalSpecs[0]) == 5,
                   "the global knob list and the attachments must stay the same length");

    constexpr const char* bandNames[ParamIDs::numBands] = { "LOW", "LOW-MID", "HIGH-MID", "HIGH" };
    constexpr const char* bandTitles[ParamIDs::numBands] = { "Low band", "Low-mid band",
                                                             "High-mid band", "High band" };
}

MyFirstCarveEQAudioProcessorEditor::MyFirstCarveEQAudioProcessorEditor (MyFirstCarveEQAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (minimumWidth, minimumHeight, 1400, 900);

    titleLabel.setText ("MyFirstCarveEQ", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    statusLabel.setText ("sidechain-driven multiband dynamic EQ", juce::dontSendNotification);
    statusLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    statusLabel.setColour (juce::Label::textColourId, textSecondary);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    // The two helpers below only touch their own widget, so the band and the
    // global rows can be built with the same code.
    const auto prepareKnob = [this] (Knob& knob, const juce::String& labelText,
                                     const char* parameterID, const juce::String& title,
                                     const juce::String& description)
    {
        styleKnobLabel (knob.label, labelText);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (parameterID) + "Slider");
        knob.slider.setTitle (title);
        knob.slider.setDescription (description);
        knob.slider.setTooltip (description);
        knob.slider.setWantsKeyboardFocus (true);

        // Double click returns the knob to the parameter's own default, so the
        // shortcut and the session state can never disagree.
        if (auto* parameter = apvts.getParameter (parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);
    };

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        auto& header = bandHeaders[(size_t) band];
        header.setText (bandNames[band], juce::dontSendNotification);
        header.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        header.setColour (juce::Label::textColourId, accent.brighter (0.2f));
        header.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (header);

        const auto title = juce::String (bandTitles[band]);

        prepareKnob (bandFrequencyKnobs[(size_t) band], "FREQ",
                     ParamIDs::bandFrequency[band], title + " frequency",
                     "Centre of the " + title.toLowerCase() + " carve.");

        prepareKnob (bandDepthKnobs[(size_t) band], "DEPTH",
                     ParamIDs::bandDepth[band], title + " depth",
                     "Deepest cut the " + title.toLowerCase() + " can apply.");

        bandFrequencyAttachments[(size_t) band] = std::make_unique<SliderAttachment> (
            apvts, ParamIDs::bandFrequency[band], bandFrequencyKnobs[(size_t) band].slider);
        bandDepthAttachments[(size_t) band] = std::make_unique<SliderAttachment> (
            apvts, ParamIDs::bandDepth[band], bandDepthKnobs[(size_t) band].slider);
    }

    for (size_t index = 0; index < globalKnobs.size(); ++index)
    {
        const auto& spec = globalSpecs[index];

        prepareKnob (globalKnobs[index], spec.label, spec.parameterID, spec.title, spec.description);

        globalAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                      globalKnobs[index].slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    updateInfoLabel();
    setSize (minimumWidth, minimumHeight);
    startTimerHz (30);
}

MyFirstCarveEQAudioProcessorEditor::~MyFirstCarveEQAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstCarveEQAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        auto cell = bandMeterAreas[(size_t) band];

        if (cell.isEmpty())
            continue;

        auto bar = cell.removeFromTop (14);

        g.setColour (textSecondary.withAlpha (0.25f));
        g.fillRoundedRectangle (bar.toFloat(), 3.0f);

        const auto proportion = juce::jlimit (0.0f, 1.0f,
                                              reductionDisplay[(size_t) band] / maximumMeterDb);

        if (proportion > 0.001f)
        {
            auto filled = bar.toFloat();
            filled.setWidth (filled.getWidth() * proportion);

            g.setColour (accent.withAlpha (0.9f));
            g.fillRoundedRectangle (filled, 3.0f);
        }

        g.setColour (textSecondary);
        g.setFont (juce::Font (juce::FontOptions (10.0f)));
        g.drawText (juce::String (reductionDisplay[(size_t) band], 1) + " dB",
                    cell, juce::Justification::centred, false);
    }
}

void MyFirstCarveEQAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (52);
    titleLabel.setBounds (header.removeFromTop (30));
    statusLabel.setBounds (header);

    auto footer = area.removeFromBottom (30);
    bypassButton.setBounds (footer.removeFromRight (120).withSizeKeepingCentre (110, 24));
    infoLabel.setBounds (footer);

    auto globalRow = area.removeFromBottom (116);
    auto meterRow  = area.removeFromBottom (34);

    area.removeFromTop (8);

    const auto columnWidth = area.getWidth() / ParamIDs::numBands;

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        auto column = juce::Rectangle<int> (area.getX() + band * columnWidth, area.getY(),
                                            columnWidth, area.getHeight()).reduced (6);

        bandHeaders[(size_t) band].setBounds (column.removeFromTop (18));

        auto frequencyRow = column.removeFromTop (column.getHeight() / 2);
        bandFrequencyKnobs[(size_t) band].label.setBounds (frequencyRow.removeFromTop (16));
        bandFrequencyKnobs[(size_t) band].slider.setBounds (frequencyRow);

        bandDepthKnobs[(size_t) band].label.setBounds (column.removeFromTop (16));
        bandDepthKnobs[(size_t) band].slider.setBounds (column);

        bandMeterAreas[(size_t) band] =
            juce::Rectangle<int> (meterRow.getX() + band * columnWidth, meterRow.getY(),
                                  columnWidth, meterRow.getHeight()).reduced (6, 2);
    }

    const auto globalWidth = globalRow.getWidth() / (int) globalKnobs.size();

    for (size_t index = 0; index < globalKnobs.size(); ++index)
    {
        auto cell = juce::Rectangle<int> (globalRow.getX() + (int) index * globalWidth,
                                          globalRow.getY(), globalWidth, globalRow.getHeight())
                        .reduced (6);

        globalKnobs[index].label.setBounds (cell.removeFromTop (16));
        globalKnobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstCarveEQAudioProcessorEditor::timerCallback()
{
    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        const auto reduction = processorRef.getBandReductionDb (band);
        auto& display = reductionDisplay[(size_t) band];

        display = juce::jmax (reduction, display * 0.82f);
    }

    updateInfoLabel();
    repaint();
}

void MyFirstCarveEQAudioProcessorEditor::updateInfoLabel()
{
    const auto channels = processorRef.getActiveChannelCount();
    const auto key = processorRef.isUsingSidechain() ? "sidechain" : "main input (no sidechain)";

    infoLabel.setText (juce::String (channels) + " ch  |  key: " + key + "  |  "
                           + juce::String (processorRef.getCurrentSampleRate() / 1000.0, 1) + " kHz / "
                           + juce::String (processorRef.getCurrentBlockSize()) + " smp",
                       juce::dontSendNotification);
}
