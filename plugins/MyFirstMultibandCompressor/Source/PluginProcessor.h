#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* crossoverLow  = "crossoverLow";
    inline constexpr const char* crossoverHigh = "crossoverHigh";
    inline constexpr const char* thresholdLow  = "thresholdLow";
    inline constexpr const char* thresholdMid  = "thresholdMid";
    inline constexpr const char* thresholdHigh = "thresholdHigh";
    inline constexpr const char* ratioLow      = "ratioLow";
    inline constexpr const char* ratioMid      = "ratioMid";
    inline constexpr const char* ratioHigh     = "ratioHigh";
    inline constexpr const char* attack        = "attack";
    inline constexpr const char* release       = "release";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandCompressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandCompressorAudioProcessor();
    ~MyFirstMultibandCompressorAudioProcessor() override;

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

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCrossoverCoefficients (double sampleRate, double lowFrequency, double highFrequency);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* crossoverLowParameter  = nullptr;
    std::atomic<float>* crossoverHighParameter = nullptr;
    std::atomic<float>* thresholdLowParameter  = nullptr;
    std::atomic<float>* thresholdMidParameter  = nullptr;
    std::atomic<float>* thresholdHighParameter = nullptr;
    std::atomic<float>* ratioLowParameter      = nullptr;
    std::atomic<float>* ratioMidParameter      = nullptr;
    std::atomic<float>* ratioHighParameter     = nullptr;
    std::atomic<float>* attackParameter        = nullptr;
    std::atomic<float>* releaseParameter       = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The crossover tree is a Linkwitz-Riley pair at each corner: the low band
    // is LP4(low), the mid is HP4(low) then LP4(high), and the high band is
    // HP4(low) then HP4(high). Summing them yields an all-pass, so the bands
    // recombine flat even before any compression is applied.
    using BiquadPair = std::array<waives::dsp::Biquad, 2>;

    std::array<BiquadPair, 2> lowBandFilter;
    std::array<BiquadPair, 2> lowAllPassFilter;
    std::array<BiquadPair, 2> midLowFilter;
    std::array<BiquadPair, 2> midHighFilter;
    std::array<BiquadPair, 2> highHighFilter;

    double lastCrossoverLow  = -1.0;
    double lastCrossoverHigh = -1.0;

    // One envelope per band, shared by every channel so the stereo image does
    // not wander when only one side is loud.
    std::array<float, 3> envelopeGain { 1.0f, 1.0f, 1.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> gainReductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandCompressorAudioProcessor)
};
