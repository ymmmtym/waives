#pragma once

#include "Oscilloscope.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstOscilloscopeAudioProcessor;

class MyFirstOscilloscopeAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstOscilloscopeAudioProcessorEditor (MyFirstOscilloscopeAudioProcessor&);
    ~MyFirstOscilloscopeAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateStatus();

    juce::Rectangle<int> getScopeArea() const;

    void drawGrid (juce::Graphics& g, juce::Rectangle<int> area) const;
    void drawTrace (juce::Graphics& g, juce::Rectangle<int> area,
                    const float* data, int numFrames, juce::Colour colour) const;
    void drawIdle (juce::Graphics& g, juce::Rectangle<int> area) const;

    MyFirstOscilloscopeAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label timebaseLabel;
    juce::Label triggerLabel;
    juce::Label channelLabel;
    juce::Label hintLabel;

    juce::Slider timebaseSlider;
    juce::Slider triggerSlider;
    juce::ComboBox channelBox;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> timebaseAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> triggerAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> channelAttachment;

    // Mid is computed once per timer tick rather than per pixel column.
    std::array<float, waives::scope::maxDisplayFrames> midBuffer {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstOscilloscopeAudioProcessorEditor)
};
