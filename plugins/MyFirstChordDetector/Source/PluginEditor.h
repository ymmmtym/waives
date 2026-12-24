#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstChordDetectorAudioProcessor;

class MyFirstChordDetectorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                       private juce::Timer
{
public:
    explicit MyFirstChordDetectorAudioProcessorEditor (MyFirstChordDetectorAudioProcessor&);
    ~MyFirstChordDetectorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateReadout();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    MyFirstChordDetectorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label subtitleLabel;
    juce::Label chordLabel;
    juce::Label detailLabel;
    juce::Label sensitivityLabel;

    juce::Slider sensitivitySlider;
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::unique_ptr<SliderAttachment> sensitivityAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChordDetectorAudioProcessorEditor)
};
