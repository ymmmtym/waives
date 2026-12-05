#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMultibandCompressorAudioProcessor;

class MyFirstMultibandCompressorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                             private juce::Timer
{
public:
    explicit MyFirstMultibandCompressorAudioProcessorEditor (MyFirstMultibandCompressorAudioProcessor&);
    ~MyFirstMultibandCompressorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawGainReduction (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstMultibandCompressorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;
    juce::Label gainReductionLabel;

    // Crossovers, three thresholds, three ratios, attack, release, output, mix.
    std::array<Knob, 12> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 12> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Meter ballistics, updated on the timer rather than from paint().
    float gainReductionDisplay = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandCompressorAudioProcessorEditor)
};
