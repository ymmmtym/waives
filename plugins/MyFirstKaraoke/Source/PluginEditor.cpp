#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff241f2c };
    const juce::Colour backgroundBottom { 0xff120f16 };
    const juce::Colour accent           { 0xffd67fb3 };
    const juce::Colour accentDim        { 0xff6a3d5a };
    const juce::Colour textPrimary      { 0xfff5f0f4 };
    const juce::Colour textSecondary    { 0xffa89aa4 };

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
        { ParamIDs::center,  "CENTRE",   "Centre",
          "How much of the band-limited centre is removed, or kept in isolate mode." },
        { ParamIDs::lowCut,  "LOW CUT",  "Low cut",
          "Lower edge of the centre band. Bass below it stays untouched." },
        { ParamIDs::highCut, "HIGH CUT", "High cut",
          "Upper edge of the centre band. Cymbals above it stay untouched." },
        { ParamIDs::width,   "WIDTH",    "Width",
          "Side gain. 0 % collapses to mono, 100 % is unchanged, 200 % widens." },
        { ParamIDs::output,  "OUTPUT",   "Output",
          "Level trim applied after the centre removal." },
    };
}

MyFirstKaraokeAudioProcessorEditor::MyFirstKaraokeAudioProcessorEditor (
        MyFirstKaraokeAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (640, 320, 1100, 620);

    titleLabel.setText ("MyFirstKaraoke", juce::dontSendNotification);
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

    styleLabel (modeLabel, "MODE");
    modeBox.setComponentID ("modeBox");
    modeBox.setTitle ("Mode");
    modeBox.setDescription ("Remove the centre channel, or solo it to hear what is being removed.");
    modeBox.setTooltip (modeBox.getDescription());
    modeBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    modeBox.setColour (juce::ComboBox::textColourId, textPrimary);
    modeBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    modeBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (modeLabel);
    addAndMakeVisible (modeBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::mode)))
        modeBox.addItemList (parameter->getAllValueStrings(), 1);

    modeAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::mode, modeBox);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (640, 340);
    startTimerHz (4);
}

MyFirstKaraokeAudioProcessorEditor::~MyFirstKaraokeAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstKaraokeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstKaraokeAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto modeRow = area.removeFromBottom (56);
    modeLabel.setBounds (modeRow.removeFromTop (16).reduced (120, 0));
    modeBox.setBounds (modeRow.removeFromTop (30).reduced (120, 0));

    area.removeFromBottom (8);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = area.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstKaraokeAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();

    infoLabel.setText (sampleRate > 0.0
                           ? juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                                 + juce::String (processorRef.getCurrentBlockSize()) + " samples"
                           : "not prepared",
                       juce::dontSendNotification);
}
