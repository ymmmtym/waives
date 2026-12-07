#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstCorrelationMeterAudioProcessor;

class MyFirstCorrelationMeterAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                          private juce::Timer
{
public:
    explicit MyFirstCorrelationMeterAudioProcessorEditor (MyFirstCorrelationMeterAudioProcessor&);
    ~MyFirstCorrelationMeterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateLabels();

    void drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area) const;
    void drawWidthBar (juce::Graphics& g, juce::Rectangle<int> area) const;

    MyFirstCorrelationMeterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label correlationLabel;
    juce::Label widthLabel;
    juce::Label verdictLabel;
    juce::Label windowLabel;
    juce::Slider windowSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> windowAttachment;

    // Ballistics for the correlation needle: fall fast, rise slowly, so a
    // momentary phase problem stays visible long enough to notice.
    float correlationDisplay = 0.0f;
    float widthDisplay = 0.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCorrelationMeterAudioProcessorEditor)
};
