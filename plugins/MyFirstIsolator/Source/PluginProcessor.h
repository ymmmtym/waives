#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "IsolatorDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowGain        = "lowGain";
    inline constexpr const char* midGain        = "midGain";
    inline constexpr const char* highGain       = "highGain";
    inline constexpr const char* lowKill        = "lowKill";
    inline constexpr const char* midKill        = "midKill";
    inline constexpr const char* highKill       = "highKill";
    inline constexpr const char* lowCrossover   = "lowCrossover";
    inline constexpr const char* highCrossover  = "highCrossover";
    inline constexpr const char* output         = "output";
    inline constexpr const char* bypass         = "bypass";
}

class MyFirstIsolatorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstIsolatorAudioProcessor();
    ~MyFirstIsolatorAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowGainParameter       = nullptr;
    std::atomic<float>* midGainParameter       = nullptr;
    std::atomic<float>* highGainParameter      = nullptr;
    std::atomic<float>* lowKillParameter       = nullptr;
    std::atomic<float>* midKillParameter       = nullptr;
    std::atomic<float>* highKillParameter      = nullptr;
    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    waives::isolator::ThreeBandSplitter splitter;

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstIsolatorAudioProcessor)
};
