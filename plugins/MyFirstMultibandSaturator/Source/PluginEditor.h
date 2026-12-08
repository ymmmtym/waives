#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMultibandSaturatorAudioProcessor;

class MyFirstMultibandSaturatorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                           private juce::Timer
{
public:
    explicit MyFirstMultibandSaturatorAudioProcessorEditor (MyFirstMultibandSaturatorAudioProcessor&);
    ~MyFirstMultibandSaturatorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawBands (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    static constexpr size_t numKnobs = 7;

    MyFirstMultibandSaturatorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    // Low band (drive + crossover), mid band (drive), output on the first row;
    // high band (drive + crossover) and mix on the second.
    std::array<Knob, numKnobs> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, numKnobs> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandSaturatorAudioProcessorEditor)
};
