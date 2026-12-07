#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "SpectrumAnalyzer.h"

#include <array>
#include <memory>

class MyFirstSpectrumAnalyzerAudioProcessor;

class MyFirstSpectrumAnalyzerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                         private juce::Timer
{
public:
    explicit MyFirstSpectrumAnalyzerAudioProcessorEditor (MyFirstSpectrumAnalyzerAudioProcessor&);
    ~MyFirstSpectrumAnalyzerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void drawSpectrum (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstSpectrumAnalyzerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    std::array<Knob, 2> knobs;

    juce::ToggleButton peakHoldButton { "Peak Hold" };
    juce::ToggleButton bypassButton   { "Bypass" };

    std::array<std::unique_ptr<SliderAttachment>, 2> attachments;
    std::unique_ptr<ButtonAttachment> peakHoldAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    std::array<float, waives::spectrum::numBins> bins {};

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectrumAnalyzerAudioProcessorEditor)
};
