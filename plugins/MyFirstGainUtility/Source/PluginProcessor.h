#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* inputTrim  = "inputTrim";
    inline constexpr const char* outputTrim = "outputTrim";
    inline constexpr const char* polarity   = "polarity";
    inline constexpr const char* bassMono   = "bassMono";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstGainUtilityAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstGainUtilityAudioProcessor();
    ~MyFirstGainUtilityAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* inputTrimParameter  = nullptr;
    std::atomic<float>* outputTrimParameter = nullptr;
    std::atomic<float>* polarityParameter   = nullptr;
    std::atomic<float>* bassMonoParameter   = nullptr;
    std::atomic<float>* bypassParameter     = nullptr;

    // One low-pass per channel defines the bass-mono split; the mono sum is
    // rebuilt from that band and the rest of the signal is left in place.
    std::array<waives::dsp::Biquad, 2> splitFilters;
    float lastSplitHz = -1.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedInputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPolarity;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMonoBlend;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGainUtilityAudioProcessor)
};
