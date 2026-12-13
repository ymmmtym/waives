#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
    const juce::Colour backgroundTop    { 0xff1f2430 };
    const juce::Colour backgroundBottom { 0xff0f1218 };
    const juce::Colour accent           { 0xff8fd0a8 };
    const juce::Colour accentDim        { 0xff4a6a58 };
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
        { ParamIDs::amount,      "AMOUNT",      "Amount",
          "How much of the learned noise is subtracted. 0 % leaves the signal alone." },
        { ParamIDs::sensitivity, "SENSITIVITY", "Sensitivity",
          "Shifts the noise estimate up or down. Raise it if hiss remains." },
        { ParamIDs::smoothing,   "SMOOTHING",   "Smoothing",
          "How slowly a bin reopens after the sound stops. More smoothing, less chirp." },
        { ParamIDs::mix,         "MIX",         "Mix",
          "Blend between the delayed dry signal and the denoised signal." },
    };
}

MyFirstSpectralDenoiserAudioProcessorEditor::MyFirstSpectralDenoiserAudioProcessorEditor (
        MyFirstSpectralDenoiserAudioProcessor& p)
    : AudioProcessorEditor (&p),
      processorRef (p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 300, 1000, 560);

    titleLabel.setText ("MyFirstSpectralDenoiser", juce::dontSendNotification);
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

    learnButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    learnButton.setColour (juce::ToggleButton::tickColourId, accent);
    learnButton.setTooltip ("Play the noise only, then switch this off to suppress it.");
    addAndMakeVisible (learnButton);
    learnAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::learn, learnButton);

    resetButton.setColour (juce::TextButton::buttonColourId, accentDim);
    resetButton.setColour (juce::TextButton::textColourOffId, textPrimary);
    resetButton.setTooltip ("Forget the learned profile.");
    resetButton.onClick = [this] { processorRef.requestProfileReset(); };
    addAndMakeVisible (resetButton);

    bypassButton.setColour (juce::ToggleButton::textColourId, textPrimary);
    bypassButton.setColour (juce::ToggleButton::tickColourId, accent);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 340);
    startTimerHz (15);
}

MyFirstSpectralDenoiserAudioProcessorEditor::~MyFirstSpectralDenoiserAudioProcessorEditor()
{
    stopTimer();
}

//==============================================================================
void MyFirstSpectralDenoiserAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);

    if (! meterBounds.isEmpty())
    {
        const auto attenuation = juce::jlimit (0.0f, 24.0f,
                                               processorRef.getAttenuationDb());
        const auto proportion = attenuation / 24.0f;

        g.setColour (backgroundTop.brighter (0.12f));
        g.fillRoundedRectangle (meterBounds.toFloat(), 4.0f);

        if (proportion > 0.0f)
        {
            auto filled = meterBounds.toFloat();
            filled.setWidth (filled.getWidth() * proportion);
            g.setColour (accent);
            g.fillRoundedRectangle (filled, 4.0f);
        }

        g.setColour (textSecondary);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText ("- " + juce::String (attenuation, 1) + " dB",
                    meterBounds, juce::Justification::centred);
    }
}

void MyFirstSpectralDenoiserAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (90).withSizeKeepingCentre (90, 24));
    footer.removeFromRight (10);
    resetButton.setBounds (footer.removeFromRight (120).withSizeKeepingCentre (120, 24));
    footer.removeFromRight (10);
    learnButton.setBounds (footer.removeFromRight (120).withSizeKeepingCentre (120, 24));
    footer.removeFromRight (10);
    meterBounds = footer.removeFromLeft (160).withSizeKeepingCentre (160, 22);

    const auto knobWidth = area.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = area.removeFromLeft (knobWidth).reduced (6);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}

//==============================================================================
void MyFirstSpectralDenoiserAudioProcessorEditor::timerCallback()
{
    const auto sampleRate = processorRef.getCurrentSampleRate();
    const auto learning = apvts.getRawParameterValue (ParamIDs::learn)->load() > 0.5f;

    juce::String status;

    if (sampleRate <= 0.0)
        status = "not prepared";
    else
        status = juce::String (sampleRate / 1000.0, 1) + " kHz  |  "
                 + juce::String (processorRef.getCurrentBlockSize()) + " samples  |  FFT 1024";

    if (learning)
        status += "  |  LEARNING";
    else
        status += processorRef.hasNoiseProfile() ? "  |  profile ready"
                                                 : "  |  no profile";

    infoLabel.setText (status, juce::dontSendNotification);

    repaint();
}
