#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMultibandTransientShaperAudioProcessor;

class MyFirstMultibandTransientShaperAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit MyFirstMultibandTransientShaperAudioProcessorEditor (MyFirstMultibandTransientShaperAudioProcessor&);
    ~MyFirstMultibandTransientShaperAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    static constexpr int numKnobs = 11;

    MyFirstMultibandTransientShaperAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label subtitleLabel;

    std::array<Knob, numKnobs> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, numKnobs> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandTransientShaperAudioProcessorEditor)
};
