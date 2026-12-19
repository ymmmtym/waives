#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowTime       = "lowTime";
    inline constexpr const char* midTime       = "midTime";
    inline constexpr const char* highTime      = "highTime";
    inline constexpr const char* lowFeedback   = "lowFeedback";
    inline constexpr const char* midFeedback   = "midFeedback";
    inline constexpr const char* highFeedback  = "highFeedback";
    inline constexpr const char* lowLevel      = "lowLevel";
    inline constexpr const char* midLevel      = "midLevel";
    inline constexpr const char* highLevel     = "highLevel";
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandDelayAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandDelayAudioProcessor();
    ~MyFirstMultibandDelayAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    // Two cascaded Butterworth biquads make a 4th-order Linkwitz-Riley section.
    // The low and high outputs of an LR4 crossover sum to an allpass, so the
    // three bands recombine without a level bump at the crossovers.
    struct LinkwitzRiley4
    {
        void setCoefficients (const waives::dsp::Coefficients& coefficients) noexcept
        {
            first.setCoefficients (coefficients);
            second.setCoefficients (coefficients);
        }

        void reset() noexcept
        {
            first.reset();
            second.reset();
        }

        float processSample (float input) noexcept
        {
            return second.processSample (first.processSample (input));
        }

        waives::dsp::Biquad first;
        waives::dsp::Biquad second;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowTimeParameter       = nullptr;
    std::atomic<float>* midTimeParameter       = nullptr;
    std::atomic<float>* highTimeParameter      = nullptr;
    std::atomic<float>* lowFeedbackParameter   = nullptr;
    std::atomic<float>* midFeedbackParameter   = nullptr;
    std::atomic<float>* highFeedbackParameter  = nullptr;
    std::atomic<float>* lowLevelParameter      = nullptr;
    std::atomic<float>* midLevelParameter      = nullptr;
    std::atomic<float>* highLevelParameter     = nullptr;
    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    std::array<waives::dsp::DelayLine, 3> delayLines;

    std::array<LinkwitzRiley4, 2> lowSplitFilters;      // low pass at lowCrossover
    std::array<LinkwitzRiley4, 2> midHighPassFilters;   // high pass at lowCrossover
    std::array<LinkwitzRiley4, 2> midLowPassFilters;    // low pass at highCrossover
    std::array<LinkwitzRiley4, 2> highSplitFilters;     // high pass at highCrossover

    // Smoothed per band so moving a time knob bends the tail instead of
    // clicking, and so a level change ramps instead of stepping.
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 3> smoothedDelaySamples;
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, 3> smoothedLevels;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandDelayAudioProcessor)
};
