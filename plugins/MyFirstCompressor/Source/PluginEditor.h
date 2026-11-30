#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstCompressorAudioProcessor;

class MyFirstCompressorAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                    private juce::Timer
{
public:
    explicit MyFirstCompressorAudioProcessorEditor (MyFirstCompressorAudioProcessor&);
    ~MyFirstCompressorAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateStatusLabel();
    void drawGainReduction (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstCompressorAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;

    // Threshold, ratio, attack, release, knee, makeup, mix.
    std::array<Knob, 7> knobs;

    juce::TextButton presetButton { "Preset" };
    juce::ToggleButton bypassButton;

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 7> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Meter ballistics, updated on the timer rather than from paint().
    float reductionDisplayDb = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCompressorAudioProcessorEditor)
};
