#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

#include <array>
#include <memory>

class MyFirstCarveEQAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                 private juce::Timer
{
public:
    explicit MyFirstCarveEQAudioProcessorEditor (MyFirstCarveEQAudioProcessor&);
    ~MyFirstCarveEQAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    static constexpr int numGlobalKnobs = 5;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstCarveEQAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;

    std::array<juce::Label, ParamIDs::numBands> bandHeaders;
    std::array<Knob, ParamIDs::numBands> bandFrequencyKnobs;
    std::array<Knob, ParamIDs::numBands> bandDepthKnobs;
    std::array<Knob, numGlobalKnobs> globalKnobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, ParamIDs::numBands> bandFrequencyAttachments;
    std::array<std::unique_ptr<SliderAttachment>, ParamIDs::numBands> bandDepthAttachments;
    std::array<std::unique_ptr<SliderAttachment>, numGlobalKnobs> globalAttachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Meter ballistics, updated on the timer rather than from paint().
    std::array<float, ParamIDs::numBands> reductionDisplay {};
    std::array<juce::Rectangle<int>, ParamIDs::numBands> bandMeterAreas;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCarveEQAudioProcessorEditor)
};
