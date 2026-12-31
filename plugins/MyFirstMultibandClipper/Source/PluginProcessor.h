#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "MultibandClipperDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* xoverLow   = "xoverLow";
    inline constexpr const char* xoverHigh  = "xoverHigh";
    inline constexpr const char* driveLow   = "driveLow";
    inline constexpr const char* driveMid   = "driveMid";
    inline constexpr const char* driveHigh  = "driveHigh";
    inline constexpr const char* ceilingLow = "ceilingLow";
    inline constexpr const char* ceilingMid = "ceilingMid";
    inline constexpr const char* ceilingHigh = "ceilingHigh";
    inline constexpr const char* knee       = "knee";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* output     = "output";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstMultibandClipperAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandClipperAudioProcessor();
    ~MyFirstMultibandClipperAudioProcessor() override;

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

    /** Highest band gain reduction seen since the last read, in dB (<= 0). */
    float readMinGainDb() noexcept { return minGainDb.exchange (0.0f); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* xoverLowParameter   = nullptr;
    std::atomic<float>* xoverHighParameter  = nullptr;
    std::array<std::atomic<float>*, waives::multibandclipper::numBands> driveParameters {};
    std::array<std::atomic<float>*, waives::multibandclipper::numBands> ceilingParameters {};
    std::atomic<float>* kneeParameter   = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedXoverLow;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedXoverHigh;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedKnee;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>,
               waives::multibandclipper::numBands> smoothedDrive;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>,
               waives::multibandclipper::numBands> smoothedCeiling;

    waives::multibandclipper::Engine engine;
    waives::multibandclipper::Settings settings;

    std::atomic<float> minGainDb { 0.0f };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandClipperAudioProcessor)
};
