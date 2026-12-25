#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "CrossoverDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowMid  = "lowMid";
    inline constexpr const char* midHigh = "midHigh";
    inline constexpr const char* lowGain = "lowGain";
    inline constexpr const char* midGain = "midGain";
    inline constexpr const char* highGain = "highGain";
    inline constexpr const char* solo    = "solo";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstCrossoverAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstCrossoverAudioProcessor();
    ~MyFirstCrossoverAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    using juce::AudioProcessor::processBlockBypassed;
    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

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
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowMidParameter   = nullptr;
    std::atomic<float>* midHighParameter  = nullptr;
    std::atomic<float>* lowGainParameter  = nullptr;
    std::atomic<float>* midGainParameter  = nullptr;
    std::atomic<float>* highGainParameter = nullptr;
    std::atomic<float>* soloParameter     = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowMid;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidHigh;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 3> smoothedGains;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 3> smoothedMasks;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    waives::crossover::ThreeBandSplitter splitter;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCrossoverAudioProcessor)
};
