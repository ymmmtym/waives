#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstChannelMatrixAudioProcessor;

class MyFirstChannelMatrixAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstChannelMatrixAudioProcessorEditor (MyFirstChannelMatrixAudioProcessor&);
    ~MyFirstChannelMatrixAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstChannelMatrixAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    std::array<Knob, 5> knobs;

    juce::ToggleButton invertLeftButton  { "Invert L" };
    juce::ToggleButton invertRightButton { "Invert R" };
    juce::ToggleButton bypassButton      { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 5> sliderAttachments;
    std::unique_ptr<ButtonAttachment> invertLeftAttachment;
    std::unique_ptr<ButtonAttachment> invertRightAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChannelMatrixAudioProcessorEditor)
};
