#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstCombFilterAudioProcessor;

class MyFirstCombFilterAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                    private juce::Timer
{
public:
    explicit MyFirstCombFilterAudioProcessorEditor (MyFirstCombFilterAudioProcessor&);
    ~MyFirstCombFilterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // The host may prepare the plugin after the editor opens, or change the
    // sample rate mid-session, so the status line is refreshed on a timer.
    void timerCallback() override;
    void refreshStatus();

    using SliderAttachment  = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment  = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstCombFilterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;

    // Frequency, feedback, damping, mix, output.
    std::array<Knob, 5> knobs;

    juce::Label polarityLabel;
    juce::ComboBox polarityBox;
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 5> attachments;
    std::unique_ptr<ComboBoxAttachment> polarityAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCombFilterAudioProcessorEditor)
};
