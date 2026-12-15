#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstIsolatorAudioProcessor;

class MyFirstIsolatorAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit MyFirstIsolatorAudioProcessorEditor (MyFirstIsolatorAudioProcessor&);
    ~MyFirstIsolatorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Band
    {
        juce::Label      label;
        juce::Slider     gain;
        juce::TextButton kill { "KILL" };
    };

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstIsolatorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label hintLabel;

    std::array<Band, 3> bands;
    std::array<Knob, 3> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 6> sliderAttachments;
    std::array<std::unique_ptr<ButtonAttachment>, 4> buttonAttachments;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstIsolatorAudioProcessorEditor)
};
