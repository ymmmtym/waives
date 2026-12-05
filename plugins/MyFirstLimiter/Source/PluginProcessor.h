#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* ceiling   = "ceiling";
    inline constexpr const char* lookahead = "lookahead";
    inline constexpr const char* release   = "release";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstLimiterAudioProcessor final : public juce::AudioProcessor,
                                           private juce::Timer
{
public:
    MyFirstLimiterAudioProcessor();
    ~MyFirstLimiterAudioProcessor() override;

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

    /** Latency the limiter is running at, in samples. The audio thread writes
        the atomic; the message thread hands the value to the host. */
    int getReportedLatencySamples() const noexcept
    {
        return reportedLatencySamples.load (std::memory_order_relaxed);
    }

    /** Hands the current latency to the host. Only the message thread may call
        this; the internal timer does it when the lookahead changes. */
    void publishLatency();

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void timerCallback() override;
    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* ceilingParameter   = nullptr;
    std::atomic<float>* lookaheadParameter = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    // Dry and limited paths are both read from this line, so the mix and the
    // bypass crossfade stay aligned with the reported latency.
    waives::dsp::DelayLine delayLine;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One gain for every channel, so the stereo image never moves.
    float envelopeGain = 1.0f;
    int holdSamples = 0;

    int maximumLookaheadSamples = 1;

    std::atomic<int>    reportedLatencySamples { 0 };
    std::atomic<int>    currentBlockSize       { 0 };
    std::atomic<double> currentSampleRate      { 0.0 };

    mutable std::atomic<float> gainReductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLimiterAudioProcessor)
};
