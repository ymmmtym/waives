#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstVUMeterAudioProcessor;

class MyFirstVUMeterAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                  private juce::Timer
{
public:
    explicit MyFirstVUMeterAudioProcessorEditor (MyFirstVUMeterAudioProcessor&);
    ~MyFirstVUMeterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateLabels();

    void drawMeter (juce::Graphics& g, juce::Rectangle<int> area, int channel) const;
    float vuToX (float vu, juce::Rectangle<int> area) const;

    MyFirstVUMeterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label channelLabels[2];
    juce::Label vuLabels[2];
    juce::Label peakLabels[2];
    juce::Label calibrationLabel;
    juce::Slider calibrationSlider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> calibrationAttachment;

    juce::Rectangle<int> meterBounds[2];

    float vuDisplay[2] { -60.0f, -60.0f };
    float peakDisplay[2] { -120.0f, -120.0f };

    // Peak marks stay put for 1.5 s at 30 Hz before they start falling.
    int peakHoldTicks[2] { 0, 0 };

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVUMeterAudioProcessorEditor)
};
