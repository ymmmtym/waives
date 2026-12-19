#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241f20 };
    const juce::Colour backgroundBottom { 0xff120f10 };
    const juce::Colour accent           { 0xffe0a15c };
    const juce::Colour accentDim        { 0xff6a5140 };
    const juce::Colour textPrimary      { 0xfff4efe9 };
    const juce::Colour textSecondary    { 0xffa89b8d };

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
        { ParamIDs::input,     "INPUT",     "Input",
          "Drive into the fixed threshold. More drive means more gain reduction." },
        { ParamIDs::attack,    "ATTACK",    "Attack",
          "How quickly the detector follows a transient. The FET range reaches 20 microseconds." },
        { ParamIDs::release,   "RELEASE",   "Release",
          "Base release time. A deep gain reduction stretches it further." },
        { ParamIDs::sidechain, "SIDECHAIN", "Sidechain",
          "High-pass on the detector only, so bass does not pump the whole mix." },
        { ParamIDs::mix,       "MIX",       "Mix",
          "Blend between the untouched input and the compressed signal." },
        { ParamIDs::output,    "OUTPUT",    "Output",
          "Make-up gain after compression." },
    };
}

MyFirstFETCompressorAudioProcessorEditor::MyFirstFETCompressorAudioProcessorEditor (
        MyFirstFETCompressorAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (680, 340, 1100, 620);

    titleLabel.setText ("MyFirstFETCompressor", juce::dontSendNotification);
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

    styleLabel (ratioLabel, "RATIO");
    ratioBox.setComponentID ("ratioBox");
    ratioBox.setTitle ("Ratio");
    ratioBox.setDescription ("Compression ratio, from a gentle 4:1 to a hard 20:1.");
    ratioBox.setTooltip (ratioBox.getDescription());
    ratioBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    ratioBox.setColour (juce::ComboBox::textColourId, textPrimary);
    ratioBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    ratioBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (ratioLabel);
    addAndMakeVisible (ratioBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::ratio)))
        ratioBox.addItemList (parameter->getAllValueStrings(), 1);

    comboAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::ratio, ratioBox);

    styleLabel (meterLabel, "GAIN REDUCTION");
    addAndMakeVisible (meterLabel);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (680, 340);
    startTimerHz (15);
}

MyFirstFETCompressorAudioProcessorEditor::~MyFirstFETCompressorAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstFETCompressorAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 86, 16.0f, (float) getWidth() - 16.0f);

    if (meterBounds.isEmpty())
        return;

    g.setColour (backgroundBottom.brighter (0.25f));
    g.fillRect (meterBounds);

    const auto fraction = juce::jlimit (0.0f, 1.0f, gainReductionDisplay / 24.0f);
    const auto filled = juce::roundToInt ((float) meterBounds.getWidth() * fraction);

    g.setColour (accent);
    g.fillRect (meterBounds.withWidth (filled));

    g.setColour (textPrimary);
    g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    g.drawText (juce::String (gainReductionDisplay, 1) + " dB", meterBounds,
                juce::Justification::centred, false);
}

void MyFirstFETCompressorAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (70);

    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto ratioArea = footer.removeFromLeft (160);
    ratioLabel.setBounds (ratioArea.removeFromTop (16));
    ratioBox.setBounds (ratioArea.removeFromTop (28));

    auto meterArea = footer.reduced (12, 0);
    meterLabel.setBounds (meterArea.removeFromTop (16));
    meterBounds = meterArea.removeFromTop (20);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = area.removeFromLeft (knobWidth).reduced (6);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstFETCompressorAudioProcessorEditor::timerCallback()
{
    const auto latest = processorRef.readGainReductionDb();
    gainReductionDisplay = juce::jmax (latest, gainReductionDisplay * 0.85f);

    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize())
                                 + " samples  |  fixed threshold -18 dBFS"
                           : "not prepared",
                       juce::dontSendNotification);

    repaint (meterBounds);
}
