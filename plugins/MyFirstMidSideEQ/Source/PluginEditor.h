#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMidSideEQAudioProcessor;

class MyFirstMidSideEQAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                   private juce::Timer
{
public:
    explicit MyFirstMidSideEQAudioProcessorEditor (MyFirstMidSideEQAudioProcessor&);
    ~MyFirstMidSideEQAudioProcessorEditor() override;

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

    MyFirstMidSideEQAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    // Two rows of four EQ knobs, then the output trim on its own.
    std::array<Knob, 9> knobs;
    std::array<juce::Label, 2> sectionLabels;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 9> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideEQAudioProcessorEditor)
};
