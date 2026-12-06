#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstAutoPanAudioProcessor;

class MyFirstAutoPanAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                 private juce::Timer
{
public:
    explicit MyFirstAutoPanAudioProcessorEditor (MyFirstAutoPanAudioProcessor&);
    ~MyFirstAutoPanAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstAutoPanAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;

    // Rate, depth, spread, mix.
    std::array<Knob, 4> knobs;

    juce::Label divisionLabel;
    juce::Label shapeLabel;
    juce::ComboBox divisionBox;
    juce::ComboBox shapeBox;

    juce::ToggleButton syncButton   { "Tempo Sync" };
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 4> attachments;
    std::unique_ptr<ComboBoxAttachment> divisionAttachment;
    std::unique_ptr<ComboBoxAttachment> shapeAttachment;
    std::unique_ptr<ButtonAttachment> syncAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoPanAudioProcessorEditor)
};
