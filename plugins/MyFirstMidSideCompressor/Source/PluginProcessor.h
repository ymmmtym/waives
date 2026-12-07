#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "MidSideCompressorDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* midThreshold  = "midThreshold";
    inline constexpr const char* midRatio      = "midRatio";
    inline constexpr const char* sideThreshold = "sideThreshold";
    inline constexpr const char* sideRatio     = "sideRatio";
    inline constexpr const char* attack        = "attack";
    inline constexpr const char* release       = "release";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMidSideCompressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMidSideCompressorAudioProcessor();
    ~MyFirstMidSideCompressorAudioProcessor() override;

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

    std::atomic<float>* midThresholdParameter  = nullptr;
    std::atomic<float>* midRatioParameter      = nullptr;
    std::atomic<float>* sideThresholdParameter = nullptr;
    std::atomic<float>* sideRatioParameter     = nullptr;
    std::atomic<float>* attackParameter        = nullptr;
    std::atomic<float>* releaseParameter       = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidThreshold;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidRatio;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideThreshold;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideRatio;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    waives::midside::Compressor midCompressor;
    waives::midside::Compressor sideCompressor;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideCompressorAudioProcessor)
};
