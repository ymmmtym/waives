#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstChannelStripAudioProcessor;

class MyFirstChannelStripAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstChannelStripAudioProcessorEditor (MyFirstChannelStripAudioProcessor&);
    ~MyFirstChannelStripAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void drawGainReduction (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    static constexpr int numKnobs = 14;

    MyFirstChannelStripAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;

    std::array<Knob, numKnobs> knobs;

    juce::ToggleButton hpfButton { "HPF" };
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, numKnobs> attachments;
    std::unique_ptr<ButtonAttachment> hpfAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Loudest gain reduction since the last timer tick, in dB.
    float meterValue = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChannelStripAudioProcessorEditor)
};
