#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstParallelCompressorAudioProcessor;

class MyFirstParallelCompressorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                            private juce::Timer
{
public:
    explicit MyFirstParallelCompressorAudioProcessorEditor (MyFirstParallelCompressorAudioProcessor&);
    ~MyFirstParallelCompressorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    static constexpr int numKnobs = 9;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstParallelCompressorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label meterLabel;

    std::array<Knob, numKnobs> knobs;

    juce::Label    listenLabel;
    juce::ComboBox listenBox;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, numKnobs> sliderAttachments;
    std::unique_ptr<ComboBoxAttachment> listenAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstParallelCompressorAudioProcessorEditor)
};
