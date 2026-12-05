#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstDitherAudioProcessor;

class MyFirstDitherAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                private juce::Timer
{
public:
    explicit MyFirstDitherAudioProcessorEditor (MyFirstDitherAudioProcessor&);
    ~MyFirstDitherAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateReadout();

    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Choice
    {
        juce::Label    label;
        juce::ComboBox box;
    };

    MyFirstDitherAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label subtitleLabel;
    juce::Label readoutLabel;

    Choice depthChoice;
    Choice modeChoice;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the boxes so they are destroyed first.
    std::unique_ptr<ComboBoxAttachment> depthAttachment;
    std::unique_ptr<ComboBoxAttachment> modeAttachment;
    std::unique_ptr<ButtonAttachment>   bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDitherAudioProcessorEditor)
};
