#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstLowPassGateAudioProcessor;

class MyFirstLowPassGateAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                     private juce::Timer
{
public:
    explicit MyFirstLowPassGateAudioProcessorEditor (MyFirstLowPassGateAudioProcessor&);
    ~MyFirstLowPassGateAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshStatus();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstLowPassGateAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label modeLabel;

    // Cutoff, depth, attack, decay, sensitivity, resonance, mix, output.
    std::array<Knob, 8> knobs;

    juce::ComboBox modeBox;
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 8> attachments;
    std::unique_ptr<ComboBoxAttachment> modeAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    float displayedEnvelope = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLowPassGateAudioProcessorEditor)
};
