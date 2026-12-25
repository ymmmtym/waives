#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstMatchEQAudioProcessor;

class MyFirstMatchEQAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                 private juce::Timer
{
public:
    explicit MyFirstMatchEQAudioProcessorEditor (MyFirstMatchEQAudioProcessor&);
    ~MyFirstMatchEQAudioProcessorEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void drawCurve (juce::Graphics& g, juce::Rectangle<int> area) const;
    void releaseClearLatch();

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    MyFirstMatchEQAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    juce::Slider amountSlider;
    juce::Slider outputSlider;
    juce::Label amountLabel;
    juce::Label outputLabel;

    juce::ToggleButton learnReferenceButton { "Learn Reference" };
    juce::ToggleButton learnSourceButton    { "Learn Source" };
    juce::TextButton   clearButton          { "Clear" };
    juce::ToggleButton bypassButton         { "Bypass" };

    std::unique_ptr<SliderAttachment> amountAttachment;
    std::unique_ptr<SliderAttachment> outputAttachment;
    std::unique_ptr<ButtonAttachment> learnReferenceAttachment;
    std::unique_ptr<ButtonAttachment> learnSourceAttachment;
    std::unique_ptr<ButtonAttachment> bypassAttachment;

    bool clearLatchHeld = false;
    int  clearLatchTicks = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMatchEQAudioProcessorEditor)
};
