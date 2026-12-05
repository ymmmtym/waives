#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

class MyFirstLoudnessMeterAudioProcessor;

class MyFirstLoudnessMeterAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                       private juce::Timer
{
public:
    explicit MyFirstLoudnessMeterAudioProcessorEditor (MyFirstLoudnessMeterAudioProcessor&);
    ~MyFirstLoudnessMeterAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateInfoLabel();
    void updateReadouts();

    struct Readout
    {
        juce::Label caption;
        juce::Label value;
    };

    MyFirstLoudnessMeterAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label statusLabel;
    juce::Label infoLabel;

    // Momentary, short-term, integrated, peak.
    std::array<Readout, 4> readouts;

    juce::Label targetCaption;
    juce::Slider targetSlider;
    juce::TextButton resetButton { "RESET INTEGRATED" };

    // Declared after the slider so it is destroyed first.
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> targetAttachment;

    float momentaryDisplay = -100.0f;
    float shortTermDisplay = -100.0f;
    float integratedDisplay = -100.0f;
    float peakDisplay = -100.0f;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLoudnessMeterAudioProcessorEditor)
};
