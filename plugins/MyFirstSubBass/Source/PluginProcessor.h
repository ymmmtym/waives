#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* focus  = "focus";
    inline constexpr const char* level  = "level";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstSubBassAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSubBassAudioProcessor();
    ~MyFirstSubBassAudioProcessor() override;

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
    void applyCoefficients (float focusHz) noexcept;
    void resetSubState() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* focusParameter  = nullptr;
    std::atomic<float>* levelParameter  = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevel;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBypass;

    // The detector low-pass keeps the flip-flop locked to the bass, and the two
    // output stages (24 dB/oct together) turn its square into a usable sine.
    std::array<waives::dsp::Biquad, 2> detectorFilters;
    std::array<waives::dsp::Biquad, 2> subFiltersA;
    std::array<waives::dsp::Biquad, 2> subFiltersB;

    // Flip-flop state: the output polarity toggles once per input zero crossing,
    // which halves the frequency. The gate fades the sub out on silence so the
    // held polarity cannot leak a DC offset.
    std::array<int, 2>   flipSign { 1, 1 };
    std::array<int, 2>   lastSign { { 0, 0 } };
    std::array<float, 2> envelope { { 0.0f, 0.0f } };
    std::array<float, 2> gateGain { { 0.0f, 0.0f } };

    float focusFrequency = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSubBassAudioProcessor)
};
