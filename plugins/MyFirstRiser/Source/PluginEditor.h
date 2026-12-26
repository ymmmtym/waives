#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "PluginProcessor.h"

#include <array>
#include <memory>

class MyFirstRiserAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                               private juce::Timer
{
public:
    explicit MyFirstRiserAudioProcessorEditor (MyFirstRiserAudioProcessor& p);
    ~MyFirstRiserAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    void timerCallback() override;
    void updateInfoLabel();
    void drawSweep (juce::Graphics& g, juce::Rectangle<int> area) const;

    MyFirstRiserAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::ComboBox sourceBox;
    juce::ToggleButton bypassButton { "Bypass" };

    struct Knob
    {
        juce::Label label;
        juce::Slider slider;
    };

    std::array<Knob, 8> knobs;
    std::array<std::unique_ptr<SliderAttachment>, 8> attachments;

    std::unique_ptr<ComboBoxAttachment> sourceAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstRiserAudioProcessorEditor)
};
