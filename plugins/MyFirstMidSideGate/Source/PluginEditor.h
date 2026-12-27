#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstMidSideGateAudioProcessor;

class MyFirstMidSideGateAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                     private juce::Timer
{
public:
    explicit MyFirstMidSideGateAudioProcessorEditor (MyFirstMidSideGateAudioProcessor&);
    ~MyFirstMidSideGateAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateStatus();
    void drawAttenuation (juce::Graphics& g, juce::Rectangle<int> area) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstMidSideGateAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;
    juce::Label attenuationLabel;

    // Mid / side thresholds, hysteresis, attack, hold, release, range, detector high-pass.
    std::array<Knob, 8> knobs;

    juce::ToggleButton midGateButton  { "Mid Gate" };
    juce::ToggleButton sideGateButton { "Side Gate" };
    juce::ToggleButton bypassButton   { "Bypass" };

    juce::Label monitorLabel;
    juce::ComboBox monitorBox;

    // Declared after the sliders so they are destroyed first.
    std::array<std::unique_ptr<SliderAttachment>, 8> attachments;
    std::unique_ptr<ButtonAttachment> midGateAttachment;
    std::unique_ptr<ButtonAttachment> sideGateAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;
    std::unique_ptr<ComboAttachment>  monitorAttachment;

    // Meter ballistics, updated on the timer rather than from paint().
    float attenuationDisplay = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideGateAudioProcessorEditor)
};
