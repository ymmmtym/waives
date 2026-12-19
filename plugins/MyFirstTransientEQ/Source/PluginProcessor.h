#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cmath>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* transient = "transient";
    inline constexpr const char* tonal     = "tonal";
    inline constexpr const char* split     = "split";
    inline constexpr const char* output    = "output";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstTransientEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstTransientEQAudioProcessor();
    ~MyFirstTransientEQAudioProcessor() override;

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

    /** The split the detector is currently reporting, 0 = tonal, 1 = transient. */
    float getTransientAmount() const noexcept { return transientAmount.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    /** RMS envelope on the squared signal, with independent attack and release. */
    struct RmsFollower
    {
        void setTimes (double sampleRate, double attackMs, double releaseMs) noexcept
        {
            attackCoeff  = (float) std::exp (-1.0 / (sampleRate * attackMs * 0.001));
            releaseCoeff = (float) std::exp (-1.0 / (sampleRate * releaseMs * 0.001));
        }

        void reset() noexcept { squared = 0.0f; }

        float process (float input) noexcept
        {
            const auto power = input * input;
            const auto coeff = power > squared ? attackCoeff : releaseCoeff;
            squared = power + coeff * (squared - power);
            return std::sqrt (squared);
        }

        float attackCoeff  = 0.0f;
        float releaseCoeff = 0.0f;
        float squared      = 0.0f;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateSlowTimes (float splitPercent) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* transientParameter = nullptr;
    std::atomic<float>* tonalParameter     = nullptr;
    std::atomic<float>* splitParameter     = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTransientDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTonalDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The pre filter removes the ripple of the waveform itself (a sine is not a
    // transient), the fast follower catches the attack and the slow one follows
    // the average, so their difference is the transient content.
    RmsFollower preFollower;
    RmsFollower fastFollower;
    RmsFollower slowFollower;

    float splitSmoothingCoeff = 0.0f;
    float smoothedSplit       = 0.0f;
    float lastSplitPercent    = -1.0f;

    std::atomic<float> transientAmount { 0.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTransientEQAudioProcessor)
};
