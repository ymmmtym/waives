#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMixCheckerAudioProcessor;

class MyFirstMixCheckerAudioProcessorEditor final : public juce::AudioProcessorEditor
{
public:
    explicit MyFirstMixCheckerAudioProcessorEditor (MyFirstMixCheckerAudioProcessor&);
    ~MyFirstMixCheckerAudioProcessorEditor() override;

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

    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label profileLabel;
    juce::ComboBox profileBox;

    std::array<Knob, 2> knobs;

    juce::ToggleButton monoButton   { "Mono" };
    juce::ToggleButton invertButton { "Invert" };
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::unique_ptr<ComboBoxAttachment> profileAttachment;
    std::array<std::unique_ptr<SliderAttachment>, 2> sliderAttachments;
    std::unique_ptr<ButtonAttachment> monoAttachment;
    std::unique_ptr<ButtonAttachment> invertAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMixCheckerAudioProcessorEditor)
};
