#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstVariMuCompressorAudioProcessor;

class MyFirstVariMuCompressorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                         private juce::Timer
{
public:
    explicit MyFirstVariMuCompressorAudioProcessorEditor (MyFirstVariMuCompressorAudioProcessor&);
    ~MyFirstVariMuCompressorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstVariMuCompressorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label ratioLabel;
    juce::Label meterLabel;

    std::array<Knob, 8> knobs;
    juce::ComboBox ratioBox;

    juce::ToggleButton bypassButton { "Bypass" };

    juce::Rectangle<int> meterBounds;

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 8> sliderAttachments;
    std::unique_ptr<ComboBoxAttachment> comboAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    float gainReductionDisplay = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVariMuCompressorAudioProcessorEditor)
};
