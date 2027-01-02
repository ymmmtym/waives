#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstStereoMatrixAudioProcessor;

class MyFirstStereoMatrixAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstStereoMatrixAudioProcessorEditor (MyFirstStereoMatrixAudioProcessor&);
    ~MyFirstStereoMatrixAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstStereoMatrixAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    // Left-to-left, left-to-right, right-to-left, right-to-right.
    std::array<Knob, 4> knobs;

    // One polarity switch per matrix cell.
    std::array<juce::ToggleButton, 4> invertButtons;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 4> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;
    std::array<std::unique_ptr<ButtonAttachment>, 4> invertAttachments;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstStereoMatrixAudioProcessorEditor)
};
