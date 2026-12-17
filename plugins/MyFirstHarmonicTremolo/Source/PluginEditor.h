#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstHarmonicTremoloAudioProcessor;

class MyFirstHarmonicTremoloAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                        private juce::Timer
{
public:
    explicit MyFirstHarmonicTremoloAudioProcessorEditor (MyFirstHarmonicTremoloAudioProcessor&);
    ~MyFirstHarmonicTremoloAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawMeters (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstHarmonicTremoloAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;
    juce::Label lowLabel;
    juce::Label highLabel;

    // Rate, depth, crossover, stereo, mix.
    std::array<Knob, 5> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 5> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Smoothed for the drawing only; the audio thread owns the real values.
    float lowDisplay  = 1.0f;
    float highDisplay = 1.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstHarmonicTremoloAudioProcessorEditor)
};
