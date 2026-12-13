#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "ScopeBuffer.h"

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
    void drawWaveform (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment    = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment    = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboBoxAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstOscilloscopeAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    std::array<Knob, 3> knobs;

    juce::ComboBox channelBox;
    juce::ComboBox edgeBox;
    juce::ToggleButton autoTriggerButton { "Auto Trigger" };
    juce::ToggleButton freezeButton      { "Freeze" };
    juce::ToggleButton bypassButton      { "Bypass" };

    std::array<std::unique_ptr<SliderAttachment>, 3> sliderAttachments;
    std::unique_ptr<ComboBoxAttachment> channelAttachment;
    std::unique_ptr<ComboBoxAttachment> edgeAttachment;
    std::unique_ptr<ButtonAttachment> autoTriggerAttachment;
    std::unique_ptr<ButtonAttachment> freezeAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    std::array<float, waives::scope::maxWindow> samples {};
    int numSamples = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstOscilloscopeAudioProcessorEditor)
};
