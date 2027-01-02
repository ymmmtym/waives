#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <memory>

class MyFirstDuckingReverbAudioProcessor;

class MyFirstDuckingReverbAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                     private juce::Timer
{
public:
    explicit MyFirstDuckingReverbAudioProcessorEditor (MyFirstDuckingReverbAudioProcessor&);
    ~MyFirstDuckingReverbAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label label;
        juce::Slider slider;
    };

    static constexpr size_t numKnobs = 6;

    void timerCallback() override;

    MyFirstDuckingReverbAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::ToggleButton bypassButton { "Bypass" };

    std::array<Knob, numKnobs> knobs;
    std::array<std::unique_ptr<SliderAttachment>, numKnobs> sliderAttachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDuckingReverbAudioProcessorEditor)
};
