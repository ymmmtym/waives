#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstTransientEQAudioProcessor;

class MyFirstTransientEQAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                    private juce::Timer
{
public:
    explicit MyFirstTransientEQAudioProcessorEditor (MyFirstTransientEQAudioProcessor&);
    ~MyFirstTransientEQAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawSplit (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstTransientEQAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    // Transient, tonal, split, output, mix.
    std::array<Knob, 5> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 5> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTransientEQAudioProcessorEditor)
};
