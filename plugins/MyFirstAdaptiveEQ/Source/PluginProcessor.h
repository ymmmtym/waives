#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "AdaptiveEqDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* amount  = "amount";
    inline constexpr const char* speed   = "speed";
    inline constexpr const char* maxGain = "maxGain";
    inline constexpr const char* target  = "target";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstAdaptiveEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAdaptiveEQAudioProcessor();
    ~MyFirstAdaptiveEQAudioProcessor() override;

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
    void updateGains() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* amountParameter  = nullptr;
    std::atomic<float>* speedParameter   = nullptr;
    std::atomic<float>* maxGainParameter = nullptr;
    std::atomic<float>* targetParameter  = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBypass;

    // Band gains in dB, smoothed so a correction never steps.
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 3> smoothedGainDb;

    waives::adaptiveeq::BandSplit split;
    std::array<float, 3> bandEnergy { 0.0f, 0.0f, 0.0f };
    std::array<float, 3> targetOffsetDb { 0.0f, 0.0f, 0.0f };

    float energyCoefficient = 0.0f;
    float currentAmount = 0.0f;
    float currentMaxGain = 0.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAdaptiveEQAudioProcessor)
};
