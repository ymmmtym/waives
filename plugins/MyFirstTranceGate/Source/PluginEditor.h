#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstTranceGateAudioProcessor;

class MyFirstTranceGateAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                   private juce::Timer
{
public:
    explicit MyFirstTranceGateAudioProcessorEditor (MyFirstTranceGateAudioProcessor&);
    ~MyFirstTranceGateAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawEnvelope (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    struct Choice
    {
        juce::Label   label;
        juce::ComboBox box;
    };

    MyFirstTranceGateAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label gainLabel;

    Choice rateChoice;
    Choice stepsChoice;

    // Depth, shape, mix.
    std::array<Knob, 3> knobs;

    std::array<juce::ToggleButton, 16> stepButtons;
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 3> knobAttachments;
    std::array<std::unique_ptr<ButtonAttachment>, 16> stepAttachments;
    std::unique_ptr<ComboAttachment> rateAttachment;
    std::unique_ptr<ComboAttachment> stepsAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Drawing only; the audio thread owns the real values.
    float gainDisplay = 1.0f;
    int   stepDisplay = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTranceGateAudioProcessorEditor)
};
