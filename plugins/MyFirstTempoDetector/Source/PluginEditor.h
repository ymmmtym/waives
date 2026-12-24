#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstTempoDetectorAudioProcessor;

class MyFirstTempoDetectorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                       private juce::Timer
{
public:
    explicit MyFirstTempoDetectorAudioProcessorEditor (MyFirstTempoDetectorAudioProcessor&);
    ~MyFirstTempoDetectorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    MyFirstTempoDetectorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label bpmCaption;
    juce::Label confidenceCaption;

    juce::Label minBpmCaption;
    juce::Label maxBpmCaption;
    juce::Label sensitivityCaption;

    juce::Slider minBpmSlider;
    juce::Slider maxBpmSlider;
    juce::Slider sensitivitySlider;

    juce::TextButton resetButton { "RESET" };

    // Declared after the sliders so they are destroyed first.
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> minBpmAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> maxBpmAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sensitivityAttachment;

    float bpmDisplay = 0.0f;
    float confidenceDisplay = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTempoDetectorAudioProcessorEditor)
};
