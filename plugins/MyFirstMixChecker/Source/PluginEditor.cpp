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
        { ParamIDs::width, "WIDTH", "Width",
          "Side gain. 100 % keeps the mix as it is, 0 % folds it to mono, 200 % widens it." },
        { ParamIDs::trim,  "TRIM",  "Trim",
          "Output level, so the simulated speaker can be matched against the full-range mix." },
    };
}

MyFirstMixCheckerAudioProcessorEditor::MyFirstMixCheckerAudioProcessorEditor (
        MyFirstMixCheckerAudioProcessor& p)
    : AudioProcessorEditor (&p),
      apvts (p.getValueTreeState())
{
    setResizable (true, true);
    setResizeLimits (560, 340, 900, 560);

    titleLabel.setText ("MyFirstMixChecker", juce::dontSendNotification);
    titleLabel.setFont (juce::Font (juce::FontOptions (22.0f, juce::Font::bold)));
    titleLabel.setColour (juce::Label::textColourId, textPrimary);
    titleLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (titleLabel);

    infoLabel.setText ("Hear the mix the way small speakers do", juce::dontSendNotification);
    infoLabel.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                                      12.0f, juce::Font::plain)));
    infoLabel.setColour (juce::Label::textColourId, accentDim.brighter (0.7f));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (infoLabel);

    styleLabel (profileLabel, "PROFILE");
    profileBox.setComponentID ("profileBox");
    profileBox.setTitle ("Profile");
    profileBox.setDescription ("Speaker simulation applied to both channels.");
    profileBox.setTooltip ("Speaker simulation applied to both channels.");
    profileBox.setColour (juce::ComboBox::backgroundColourId, backgroundTop.brighter (0.08f));
    profileBox.setColour (juce::ComboBox::textColourId, textPrimary);
    profileBox.setColour (juce::ComboBox::outlineColourId, accentDim);
    profileBox.setColour (juce::ComboBox::arrowColourId, accent);
    addAndMakeVisible (profileLabel);
    addAndMakeVisible (profileBox);

    if (auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (
            apvts.getParameter (ParamIDs::profile)))
        profileBox.addItemList (parameter->getAllValueStrings(), 1);

    profileAttachment = std::make_unique<ComboBoxAttachment> (apvts, ParamIDs::profile,
                                                              profileBox);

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

    const auto styleToggle = [this] (juce::ToggleButton& button, const char* id,
                                     const char* title, const char* description)
    {
        button.setComponentID (id);
        button.setTitle (title);
        button.setDescription (description);
        button.setTooltip (description);
        button.setColour (juce::ToggleButton::textColourId, textPrimary);
        button.setColour (juce::ToggleButton::tickColourId, accent);
        addAndMakeVisible (button);
    };

    styleToggle (monoButton, "monoButton", "Mono",
                 "Sum both channels to mono, the way a phone speaker or a club PA does.");
    styleToggle (invertButton, "invertButton", "Invert",
                 "Flip the polarity of both channels to check for absolute phase problems.");
    styleToggle (bypassButton, "bypassButton", "Bypass",
                 "Pass the input straight through.");

    monoAttachment   = std::make_unique<ButtonAttachment> (apvts, ParamIDs::mono, monoButton);
    invertAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::invert, invertButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (apvts, ParamIDs::bypass, bypassButton);

    setSize (560, 340);
}

MyFirstMixCheckerAudioProcessorEditor::~MyFirstMixCheckerAudioProcessorEditor() = default;

//==============================================================================
void MyFirstMixCheckerAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (backgroundTop, 0.0f, 0.0f,
                                             backgroundBottom, 0.0f, (float) getHeight(),
                                             false));
    g.fillAll();

    g.setColour (accentDim);
    g.drawHorizontalLine (getHeight() - 46, 16.0f, (float) getWidth() - 16.0f);
}

void MyFirstMixCheckerAudioProcessorEditor::resized()
{
    auto area = getLocalBounds().reduced (16);

    auto header = area.removeFromTop (46);
    titleLabel.setBounds (header.removeFromTop (30));
    infoLabel.setBounds (header);

    auto footer = area.removeFromBottom (46);
    bypassButton.setBounds (footer.removeFromRight (110).withSizeKeepingCentre (100, 24));

    auto profileRow = area.removeFromTop (44);
    profileLabel.setBounds (profileRow.removeFromLeft (70));
    profileBox.setBounds (profileRow.removeFromLeft (220).withSizeKeepingCentre (220, 28));

    area.removeFromTop (8);

    auto toggleRow = area.removeFromBottom (32);

    for (auto* button : { &monoButton, &invertButton })
        button->setBounds (toggleRow.removeFromLeft (100).reduced (4, 0));

    auto knobRow = area;

    const auto knobWidth = knobRow.getWidth() / (int) knobs.size();

    for (size_t index = 0; index < knobs.size(); ++index)
    {
        auto cell = knobRow.removeFromLeft (knobWidth).reduced (8);
        knobs[index].label.setBounds (cell.removeFromTop (16));
        knobs[index].slider.setBounds (cell);
    }
}
