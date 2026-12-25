#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241f30 };
    const juce::Colour backgroundBottom { 0xff12100f };
    const juce::Colour accent           { 0xffd28f6f };
    const juce::Colour accentDim        { 0xff6a5347 };
    const juce::Colour textPrimary      { 0xfff7f2f0 };
    const juce::Colour textSecondary    { 0xffad9f98 };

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
        { ParamIDs::threshold, "THRESHOLD", "Threshold",
          "Level where the compressed path starts squashing. The dry signal is never squashed." },
        { ParamIDs::ratio,     "RATIO",     "Ratio",
          "How hard the compressed path is squashed above the threshold." },
        { ParamIDs::knee,      "KNEE",      "Knee",
          "Soft-knee width of the compressed path's curve." },
        { ParamIDs::attack,    "ATTACK",    "Attack",
          "How fast the compressed path clamps down on a transient." },
        { ParamIDs::release,   "RELEASE",   "Release",
          "How fast the compressed path returns to unity." },
        { ParamIDs::highPass,  "WET HPF",   "Wet high pass",
          "Low end kept out of the squashed path so the blend does not muddy the bass." },
        { ParamIDs::crush,     "CRUSH",     "Crush",
          "Saturation on the compressed path. 0 % leaves it clean." },
        { ParamIDs::wetGain,   "WET GAIN",  "Wet gain",
          "Level of the compressed path before the blend. 0 dB keeps it as compressed." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "How much compressed signal sits under the dry one. 0 % is the untouched input." },
    };
}

MyFirstParallelCompressorAudioProcessorEditor::MyFirstParallelCompressorAudioProcessorEditor (
        MyFirstParallelCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 460, 980, 760);

    titleLabel.setText ("MyFirstParallelCompressor", juce::dontSendNotification);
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
                                                       12.0f, juce::Font::plain)));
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

    styleLabel (listenLabel, "LISTEN");
    listenBox.setComponentID ("listenBox");
    listenBox.setTitle ("Listen");
    listenBox.setDescription ("Solo the compressed path, or hear only what it adds.");
    listenBox.setTooltip (listenBox.getDescription());
    listenBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    listenBox.setColour (juce::ComboBox::textColourId, textPrimary);
    listenBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    listenBox.setColour (juce::ComboBox::arrowColourId, accent);

    addAndMakeVisible (listenLabel);
    addAndMakeVisible (listenBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::listen)))
        listenBox.addItemList (parameter->getAllValueStrings(), 1);

    listenAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::listen, listenBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 460);
    startTimerHz (10);
}

MyFirstParallelCompressorAudioProcessorEditor::~MyFirstParallelCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstParallelCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstParallelCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (28));
    infoLabel.setBounds (header.removeFromLeft (header.getWidth() - 130));
    meterLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);

    listenLabel.setBounds (footer.removeFromLeft (60).withSizeKeepingCentre (60, 16));
    listenBox.setBounds (footer.removeFromLeft (130).withSizeKeepingCentre (130, 26));
    footer.removeFromLeft (12);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    constexpr int columns = 3;
    const auto rows = (numKnobs + columns - 1) / columns;
    const auto cellHeight = juce::jmax (1, area.getHeight() / rows);
    const auto cellWidth  = juce::jmax (1, area.getWidth() / columns);

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        const auto column = (int) index % columns;
        const auto row = (int) index / columns;

        auto cell = juce::Rectangle<int> (area.getX() + column * cellWidth,
                                          area.getY() + row * cellHeight,
                                          cellWidth, cellHeight).reduced (6);

        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstParallelCompressorAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);

    const auto reduction = processorRef.getGainReductionDb();

    meterLabel.setText ("GR  " + juce::String (reduction, 1) + " dB",
                        juce::dontSendNotification);
}
