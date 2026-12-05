#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* bits       = "bits";
    inline constexpr const char* downsample = "downsample";
    inline constexpr const char* drive      = "drive";
    inline constexpr const char* tone       = "tone";
    inline constexpr const char* output     = "output";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstBitCrusherAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstBitCrusherAudioProcessor();
    ~MyFirstBitCrusherAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;   // keep the double-precision overload visible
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
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateToneCoefficients (float toneAmount, double sampleRate);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* bitsParameter       = nullptr;
    std::atomic<float>* downsampleParameter = nullptr;
    std::atomic<float>* driveParameter      = nullptr;
    std::atomic<float>* toneParameter       = nullptr;
    std::atomic<float>* outputParameter     = nullptr;
    std::atomic<float>* mixParameter        = nullptr;
    std::atomic<float>* bypassParameter     = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTone;

    // One filter and one sample-and-hold value per channel; the hold counter is
    // shared so both channels switch at the same sample.
    std::array<waives::dsp::Biquad, 2> toneFilters;
    std::array<float, 2> heldSamples { 0.0f, 0.0f };
    int holdCounter = 0;
    int toneUpdateCountdown = 0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstBitCrusherAudioProcessor)
};
