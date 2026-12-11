#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* ceiling       = "ceiling";
    inline constexpr const char* release       = "release";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandLimiterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandLimiterAudioProcessor();
    ~MyFirstMultibandLimiterAudioProcessor() override;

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
    /** Peak gain reduction since the last call, in positive decibels. Reading
        it clears it, so the editor's timer owns the meter ballistics. */
    float getGainReductionDb() const noexcept;

    int getReportedLatencySamples() const noexcept
    {
        return reportedLatencySamples.load (std::memory_order_relaxed);
    }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCrossoverCoefficients (double sampleRate);

    static constexpr int    maxChannels = 2;
    static constexpr double lookaheadMs = 5.0;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* ceilingParameter       = nullptr;
    std::atomic<float>* releaseParameter       = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    // [stage][channel]: 0 = low band LP, 1 = high-passed remainder, 2 = mid
    // band LP, 3 = high band HP. Each stage is a cascade of two Butterworth
    // biquads, i.e. a 24 dB/oct Linkwitz-Riley section.
    std::array<std::array<waives::dsp::Biquad, maxChannels>, 4> filters;

    // The final brickwall is the only stage that delays, so the dry path only
    // needs to match one lookahead window.
    waives::dsp::DelayLine limiterDelay;
    waives::dsp::DelayLine dryDelay;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    // One gain per band (linked across channels) and one for the final limiter.
    std::array<float, 3> bandGain { 1.0f, 1.0f, 1.0f };
    float limiterGain = 1.0f;
    int holdSamples = 0;

    int latencySamples = 1;

    std::atomic<int>    reportedLatencySamples { 0 };
    std::atomic<int>    currentBlockSize       { 0 };
    std::atomic<double> currentSampleRate      { 0.0 };

    mutable std::atomic<float> gainReductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandLimiterAudioProcessor)
};
