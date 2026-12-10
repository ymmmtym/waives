#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstStereoAlignerAudioProcessor;

class MyFirstStereoAlignerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                      private juce::Timer
{
public:
    explicit MyFirstStereoAlignerAudioProcessorEditor (MyFirstStereoAlignerAudioProcessor&);
    ~MyFirstStereoAlignerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    MyFirstStereoAlignerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;
    juce::Label correlationLabel;
    juce::Label statusLabel;

    juce::Label  delayLabel;
    juce::Slider delaySlider;

    juce::Label    channelLabel;
    juce::ComboBox channelBox;

    juce::Label    polarityLabel;
    juce::ComboBox polarityBox;

    juce::TextButton   autoAlignButton { "Auto Align" };
    juce::ToggleButton bypassButton    { "Bypass" };

    // Declared after the controls so they are destroyed first.
    std::unique_ptr<SliderAttachment>   delayAttachment;
    std::unique_ptr<ComboBoxAttachment> channelAttachment;
    std::unique_ptr<ComboBoxAttachment> polarityAttachment;
    std::unique_ptr<ButtonAttachment>   bypassAttachment;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstStereoAlignerAudioProcessorEditor)
};
