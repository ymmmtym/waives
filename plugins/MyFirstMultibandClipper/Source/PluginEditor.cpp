#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xffe0a15a };
    const juce::Colour accentDim        { 0xff6a5a45 };
    const juce::Colour textPrimary      { 0xfff0f4f7 };
    const juce::Colour textSecondary    { 0xff98a4ad };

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

    struct KnobSpec
    {
        const char* parameterID;
        const char* label;
        const char* title;
        const char* description;
    };

    // Grid order: crossover / global controls on the first row, one row of
    // drive + ceiling per band below it.
    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::xoverLow,   "LOW XOVER",   "Low / Mid Crossover",
          "Bands below this frequency go to the low clipper." },
        { ParamIDs::xoverHigh,  "HIGH XOVER",  "Mid / High Crossover",
          "Bands above this frequency go to the high clipper." },
        { ParamIDs::knee,       "KNEE",        "Knee",
          "0 % clips hard at the ceiling, 100 % bends in from silence." },
        { ParamIDs::mix,        "MIX",         "Mix",
          "Blends the clipped signal back with the untouched input." },
        { ParamIDs::driveLow,   "LOW DRIVE",   "Low Drive",
          "Pushes the low band into its ceiling." },
        { ParamIDs::ceilingLow, "LOW CEIL",    "Low Ceiling",
          "Peak level the low band is never allowed to exceed." },
        { ParamIDs::driveMid,   "MID DRIVE",   "Mid Drive",
          "Pushes the mid band into its ceiling." },
        { ParamIDs::ceilingMid, "MID CEIL",    "Mid Ceiling",
          "Peak level the mid band is never allowed to exceed." },
        { ParamIDs::driveHigh,  "HIGH DRIVE",  "High Drive",
          "Pushes the high band into its ceiling." },
        { ParamIDs::ceilingHigh, "HIGH CEIL",  "High Ceiling",
          "Peak level the high band is never allowed to exceed." },
        { ParamIDs::output,     "OUTPUT",      "Output",
          "Makeup gain after the clippers." },
    };

    constexpr int columns = 4;
}

MyFirstMultibandClipperAudioProcessorEditor::MyFirstMultibandClipperAudioProcessorEditor (
        MyFirstMultibandClipperAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 360, 1000, 700);

    titleLabel.setText ("MyFirstMultibandClipper", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    meterLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                       12.0f, juce::Font::bold)));
    meterLabel.setColour (juce::Label::textColourId, accent);
    meterLabel.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (meterLabel);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto& knob = knobs[index];
        const auto& spec = knobSpecs[index];

        styleLabel (knob.label, spec.label);
        styleRotary (knob.slider);

        knob.slider.setComponentID (juce::String (spec.parameterID) + "Slider");
        knob.slider.setTitle (spec.title);
        knob.slider.setDescription (spec.description);
        knob.slider.setTooltip (spec.description);

        if (auto* parameter = apvts.getParameter (spec.parameterID))
            knob.slider.setDoubleClickReturnValue (
                true, parameter->convertFrom0to1 (parameter->getDefaultValue()));

        addAndMakeVisible (knob.label);
        addAndMakeVisible (knob.slider);

        sliderAttachments[index] = std::make_unique<SliderAttachment> (apvts, spec.parameterID,
                                                                       knob.slider);
    }

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (680, 420);
    startTimerHz (15);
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

    g.setColour (accentDim.withAlpha (0.6f));
    g.drawHorizontalLine (46, 16.0f, (float) getWidth() - 16.0f);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMultibandClipperAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    infoLabel.setBounds (header.removeFromRight (300).withSizeKeepingCentre (300, 20));
    titleLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));
    meterLabel.setBounds (footer.removeFromRight (180).withSizeKeepingCentre (180, 20));

    const auto rows = (numKnobs + columns - 1) / columns;
    const auto cellHeight = area.getHeight() / rows;

    for (int index = 0; index < numKnobs; ++index)
    {
        const auto row = index / columns;
        const auto column = index % columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * area.getWidth() / columns,
                                          area.getY() + row * cellHeight,
                                          area.getWidth() / columns,
                                          cellHeight).reduced (8);

        knobs[(size_t) index].label.setBounds (cell.removeFromTop (16));
        knobs[(size_t) index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstMultibandClipperAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    const auto reduction = processorRef.readMinGainDb();

    meterLabel.setText (reduction < -0.05f ? "GR  " + juce::String (reduction, 1) + " dB"
                                           : "GR  0.0 dB",
                        juce::dontSendNotification);
}
