#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowWidth      = "lowWidth";
    inline constexpr const char* midWidth      = "midWidth";
    inline constexpr const char* highWidth     = "highWidth";
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandImagerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandImagerAudioProcessor();
    ~MyFirstMultibandImagerAudioProcessor() override;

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
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCrossoverCoefficients (double sampleRate) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowWidthParameter      = nullptr;
    std::atomic<float>* midWidthParameter      = nullptr;
    std::atomic<float>* highWidthParameter     = nullptr;
    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    // Smoothed per sample so a knob move ramps instead of stepping. A width of
    // exactly 1 leaves the band untouched, which keeps the neutral setting a
    // pass-through.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The side signal is split with Linkwitz-Riley 4th-order crossovers: two
    // cascaded Butterworth sections, so the bands meet at -6 dB and the two
    // halves of a split sum to a 2nd-order allpass. The low band is aligned
    // through the high crossover's allpass so the three bands add up with a
    // flat magnitude; the remaining allpass phase is inaudible on its own.
    std::array<waives::dsp::Biquad, 2> lowBandFilters;       // LP4 at low crossover
    std::array<waives::dsp::Biquad, 2> lowBandHighFilters;   // HP4 at low crossover
    std::array<waives::dsp::Biquad, 2> midBandFilters;       // LP4 at high crossover
    std::array<waives::dsp::Biquad, 2> highBandFilters;      // HP4 at high crossover
    waives::dsp::Biquad lowAlignFilter;                      // AP2 at high crossover

    float lastLowCrossover  = -1000.0f;
    float lastHighCrossover = -1000.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandImagerAudioProcessor)
};
