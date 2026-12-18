#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "SpectrogramAnalyzer.h"

#include <array>
#include <memory>
#include <vector>

class MyFirstSpectrogramAudioProcessor;

class MyFirstSpectrogramAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                     private juce::Timer
{
public:
    explicit MyFirstSpectrogramAudioProcessorEditor (MyFirstSpectrogramAudioProcessor&);
    ~MyFirstSpectrogramAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void rebuildHistory (int columns);
    void pushColumn (const std::array<float, waives::spectrogram::numBins>& bins);
    void drawWaterfall (juce::Graphics& g, juce::Rectangle<int> area) const;
    juce::Colour colourFor (float db) const;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Knob
    {
        juce::Label  label;
        juce::Slider slider;
    };

    MyFirstSpectrogramAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label infoLabel;

    std::array<Knob, 3> knobs;
    juce::ToggleButton freezeButton { "Freeze" };

    std::array<std::unique_ptr<SliderAttachment>, 3> attachments;
    std::unique_ptr<ButtonAttachment> freezeAttachment;

    // One column of bins per displayed time step; the newest column is the one
    // before writeColumn.
    std::vector<float> history;
    int numColumns = 0;
    int writeColumn = 0;

    std::array<float, waives::spectrogram::numBins> latest {};
    double columnsDue = 0.0;
    juce::uint32 lastTickMs = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectrogramAudioProcessorEditor)
};
