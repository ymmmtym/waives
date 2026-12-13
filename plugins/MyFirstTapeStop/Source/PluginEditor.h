#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstTapeStopAudioProcessor;

class MyFirstTapeStopAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                  private juce::Timer
{
public:
    explicit MyFirstTapeStopAudioProcessorEditor (MyFirstTapeStopAudioProcessor&);
    ~MyFirstTapeStopAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // The host may prepare the plugin after the editor opens, or change the
    // sample rate mid-session, so the status line is refreshed on a timer.
    void timerCallback() override;
    void refreshStatus();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstTapeStopAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;

    // Time, curve, output.
    std::array<Knob, 3> knobs;

    juce::ToggleButton stopButton   { "STOP" };
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 3> attachments;
    std::unique_ptr<ButtonAttachment> stopAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTapeStopAudioProcessorEditor)
};
