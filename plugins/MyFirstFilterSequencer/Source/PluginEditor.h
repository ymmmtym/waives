#pragma once

#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstFilterSequencerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                         private juce::Timer
{
public:
    explicit MyFirstFilterSequencerAudioProcessorEditor (MyFirstFilterSequencerAudioProcessor&);
    ~MyFirstFilterSequencerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    // The host may prepare the plugin after the editor opens, and the pattern
    // keeps running while the editor is open, so both readouts follow a timer.
    void timerCallback() override;
    void refreshStatus();

    using SliderAttachment    = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment    = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboBoxAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    struct Choice
    {
        juce::Label    label;
        juce::ComboBox box;
    };

    MyFirstFilterSequencerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;

    std::array<Choice, 3> choices;
    std::array<Knob, 5> knobs;
    std::array<juce::Slider, ParamIDs::maxSteps> stepSliders;
    std::array<juce::Label, ParamIDs::maxSteps> stepLabels;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 5> knobAttachments;
    std::array<std::unique_ptr<SliderAttachment>, ParamIDs::maxSteps> stepAttachments;
    std::array<std::unique_ptr<ComboBoxAttachment>, 3> choiceAttachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    int paintedStep = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstFilterSequencerAudioProcessorEditor)
};
