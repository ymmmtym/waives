#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <vector>

class MyFirstGoniometerAudioProcessor;

class MyFirstGoniometerAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                                    private juce::Timer
{
public:
    explicit MyFirstGoniometerAudioProcessorEditor (MyFirstGoniometerAudioProcessor&);
    ~MyFirstGoniometerAudioProcessorEditor() override;

    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateReadouts();

    void drawScope (juce::Graphics& g, juce::Rectangle<int> area) const;
    void drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area) const;

    MyFirstGoniometerAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    juce::Label titleLabel;
    juce::Label correlationLabel;
    juce::Label widthLabel;

    juce::Slider zoomSlider;
    juce::Slider decaySlider;
    juce::Slider holdSlider;
    juce::Label zoomLabel;
    juce::Label decayLabel;
    juce::Label holdLabel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> zoomAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> decayAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> holdAttachment;

    // The scope keeps the last few frames of points so a fast passage leaves a
    // fading trail, which is what makes phase problems visible.
    static constexpr int trailFrames = 24;
    static constexpr int pointsPerFrame = 1024;

    std::array<std::vector<juce::Point<float>>, trailFrames> trail;
    std::vector<juce::Point<float>> pointScratch;
    int trailHead = 0;

    juce::TooltipWindow tooltipWindow { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGoniometerAudioProcessorEditor)
};
