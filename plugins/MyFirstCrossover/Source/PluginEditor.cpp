#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xff6fb3d2 };
    const juce::Colour accentDim        { 0xff3d5a6a };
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

    constexpr KnobSpec knobSpecs[] = {
        { ParamIDs::lowMid, "LOW / MID", "Low / Mid",
          "Split point between the low and mid band. Both halves of the LR4 pair move together." },
        { ParamIDs::midHigh, "MID / HIGH", "Mid / High",
          "Split point between the mid and high band." },
        { ParamIDs::lowGain, "LOW", "Low Gain",
          "Level of the low band, -24 dB to +12 dB." },
        { ParamIDs::midGain, "MID", "Mid Gain",
          "Level of the mid band, -24 dB to +12 dB." },
        { ParamIDs::highGain, "HIGH", "High Gain",
          "Level of the high band, -24 dB to +12 dB." },
    };
}

MyFirstCrossoverAudioProcessorEditor::MyFirstCrossoverAudioProcessorEditor (
        MyFirstCrossoverAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (520, 340, 900, 620);

    titleLabel.setText ("MyFirstCrossover", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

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

    for (size_t index = 0; index < bandLabels.size(); ++index)
    {
        styleLabel (bandLabels[index], juce::StringArray { "LOW BAND", "MID BAND", "HIGH BAND" }[(int) index]);
        addAndMakeVisible (bandLabels[index]);
    }

    styleLabel (soloLabel, "SOLO");
    soloBox.addItemList ({ "Off", "Low", "Mid", "High" }, 1);
    soloBox.setComponentID ("soloBox");
    soloBox.setTitle ("Solo");
    soloBox.setDescription ("Solo one band to hear what it carries; Off sums all three bands.");
    soloBox.setTooltip (soloBox.getDescription());
    addAndMakeVisible (soloLabel);
    addAndMakeVisible (soloBox);
    soloAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::solo, soloBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (600, 380);
    startTimerHz (4);
}

MyFirstCrossoverAudioProcessorEditor::~MyFirstCrossoverAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstCrossoverAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstCrossoverAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto splitRow = area.removeFromTop (92);
    const auto splitWidth = splitRow.getWidth() / 2;

    for (size_t index = 0; index < 2; ++index)
    {
        auto cell = splitRow.removeFromLeft (splitWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }

    auto soloRow = area.removeFromBottom (46);
    soloLabel.setBounds (soloRow.removeFromLeft (60));
    soloBox.setBounds (soloRow.removeFromLeft (140).withSizeKeepingCentre (140, 26));

    const auto bandWidth = area.getWidth() / (int) bandLabels.size();

    for (size_t index = 0; index < bandLabels.size(); ++index)
    {
        auto cell = area.removeFromLeft (bandWidth).reduced (8);
        bandLabels[index].setBounds (cell.removeFromTop (16));

        auto& knob = knobs[index + 2];
        knob.label.setBounds (cell.removeFromTop (14));
        knob.slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstCrossoverAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  "
                                 + "LR4, 0 samples latency"
                           : "not prepared",
                       juce::dontSendNotification);
}
