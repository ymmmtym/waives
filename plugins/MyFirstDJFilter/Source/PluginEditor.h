#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstDJFilterAudioProcessor;

class MyFirstDJFilterAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit MyFirstDJFilterAudioProcessorEditor (MyFirstDJFilterAudioProcessor&);
    ~MyFirstDJFilterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstDJFilterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    std::array<Knob, 4> knobs;
    juce::Label slopeLabel;
    juce::ComboBox slopeBox;
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 4> sliderAttachments;
    std::unique_ptr<ComboBoxAttachment> comboAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDJFilterAudioProcessorEditor)
};
