#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

class MyFirstTruePeakMeterAudioProcessor;

class MyFirstTruePeakMeterAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                       private juce::Timer
{
public:
    explicit MyFirstTruePeakMeterAudioProcessorEditor (MyFirstTruePeakMeterAudioProcessor&);
    ~MyFirstTruePeakMeterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void drawMeter (juce::Graphics& g, juce::Rectangle<float> area,
                    float levelDb, juce::Colour colour, const juce::String& caption) const;

    MyFirstTruePeakMeterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label sampleReadout;
    juce::Label truePeakReadout;
    juce::Label referenceLabel;

    juce::Slider referenceSlider;
    juce::ToggleButton holdButton { "Hold" };
    juce::TextButton resetButton { "Reset" };

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> referenceAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> holdAttachment;

    // Displayed levels in dBFS, released towards the incoming value so the bars
    // do not flicker at the timer's frame rate.
    float displayedSampleDb = -100.0f;
    float displayedTruePeakDb = -100.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTruePeakMeterAudioProcessorEditor)
};
