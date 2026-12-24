#pragma once

#include "ChordDetector.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* sensitivity = "sensitivity";
    inline constexpr const char* bypass      = "bypass";
}

class MyFirstChordDetectorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstChordDetectorAudioProcessor();
    ~MyFirstChordDetectorAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    //==========================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==========================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==========================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==========================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==========================================================================
    /** Runs one analysis on the newest window. Message thread only.

        Returns false while fewer than a full window of samples has arrived,
        in which case the last result stays as it is.
    */
    bool pullAnalysis();

    /** The chord found by the last pullAnalysis(). root == -1 means none. */
    waives::chord::Chord getChord() const noexcept { return chord; }

    /** The smoothed chroma behind the current chord, for the editor's bars. */
    const std::array<float, waives::chord::numPitchClasses>& getChroma() const noexcept
    {
        return lastChroma;
    }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* sensitivityParameter = nullptr;
    std::atomic<float>* bypassParameter      = nullptr;

    waives::chord::Detector detector;

    // Message-thread state: only pullAnalysis() and the editor touch these.
    std::array<float, waives::chord::numPitchClasses> smoothedChroma {};
    std::array<float, waives::chord::numPitchClasses> lastChroma {};
    waives::chord::Chord chord;

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChordDetectorAudioProcessor)
};
