#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate      = "rate";
    inline constexpr const char* depth     = "depth";
    inline constexpr const char* crossover = "crossover";
    inline constexpr const char* stereo    = "stereo";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstHarmonicTremoloAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstHarmonicTremoloAudioProcessor();
    ~MyFirstHarmonicTremoloAudioProcessor() override;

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
    /** Band gains from the last processed sample, so the editor can draw the
        meters without recomputing the LFO. */
    float getCurrentLowGain()  const noexcept { return currentLowGain.load (std::memory_order_relaxed); }
    float getCurrentHighGain() const noexcept { return currentHighGain.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter      = nullptr;
    std::atomic<float>* depthParameter     = nullptr;
    std::atomic<float>* crossoverParameter = nullptr;
    std::atomic<float>* stereoParameter    = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    // Depth, crossover and the stereo phase offset are smoothed so knob moves
    // sweep instead of stepping.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDepth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPhaseOffset;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedCrossover;

    // [channel][band]: band 0 is the low side, band 1 the high side.
    std::array<std::array<waives::dsp::Biquad, 2>, 2> bandFilters;

    // 0..1 through one LFO cycle, shared by every channel; the right channel
    // reads it shifted by the stereo offset.
    double lfoPhase = 0.0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentLowGain    { 1.0f };
    std::atomic<float>  currentHighGain   { 1.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstHarmonicTremoloAudioProcessor)
};
