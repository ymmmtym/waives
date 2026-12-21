#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstVolumeShaperAudioProcessor;

class MyFirstVolumeShaperAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstVolumeShaperAudioProcessorEditor (MyFirstVolumeShaperAudioProcessor&);
    ~MyFirstVolumeShaperAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void drawEnvelope (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstVolumeShaperAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;

    juce::Label rateLabel;
    juce::Label shapeLabel;
    juce::ComboBox rateBox;
    juce::ComboBox shapeBox;

    // Depth, curve, offset, smooth, mix.
    std::array<Knob, 5> knobs;

    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::unique_ptr<ComboBoxAttachment> rateAttachment;
    std::unique_ptr<ComboBoxAttachment> shapeAttachment;
    std::array<std::unique_ptr<SliderAttachment>, 5> attachments;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    // Smoothed for the drawing only; the audio thread owns the real value.
    float gainDisplay = 1.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVolumeShaperAudioProcessorEditor)
};
