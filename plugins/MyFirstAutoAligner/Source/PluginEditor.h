#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstAutoAlignerAudioProcessor;

class MyFirstAutoAlignerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                    private juce::Timer
{
public:
    explicit MyFirstAutoAlignerAudioProcessorEditor (MyFirstAutoAlignerAudioProcessor&);
    ~MyFirstAutoAlignerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    MyFirstAutoAlignerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label detectedLabel;

    juce::Label  trimLabel;
    juce::Slider trimSlider;

    juce::Label    polarityLabel;
    juce::ComboBox polarityBox;

    juce::ToggleButton autoButton { "Auto" };
    juce::ToggleButton bypassButton { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::unique_ptr<SliderAttachment> trimAttachment;
    std::unique_ptr<ComboBoxAttachment> polarityAttachment;
    std::unique_ptr<ButtonAttachment> autoAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoAlignerAudioProcessorEditor)
};
