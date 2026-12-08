#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PitchDetector.h"

#include <memory>

class MyFirstTunerAudioProcessor;

class MyFirstTunerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                               private juce::Timer
{
public:
    explicit MyFirstTunerAudioProcessorEditor (MyFirstTunerAudioProcessor&);
    ~MyFirstTunerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void drawMeter (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    MyFirstTunerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label noteLabel;
    juce::Label frequencyLabel;
    juce::Label centsLabel;
    juce::Label referenceCaption;

    juce::Slider referenceSlider;
    juce::ToggleButton muteButton { "Mute output" };
    juce::ToggleButton bypassButton { "Bypass" };

    std::unique_ptr<SliderAttachment> referenceAttachment;
    std::unique_ptr<ButtonAttachment> muteAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    waives::tuner::Reading reading;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTunerAudioProcessorEditor)
};
