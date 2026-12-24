#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowBoostFrequency  = "lowBoostFrequency";
    inline constexpr const char* lowBoostGain       = "lowBoostGain";
    inline constexpr const char* lowCutFrequency    = "lowCutFrequency";
    inline constexpr const char* lowCutGain         = "lowCutGain";
    inline constexpr const char* highBoostFrequency = "highBoostFrequency";
    inline constexpr const char* highBoostGain      = "highBoostGain";
    inline constexpr const char* highBandwidth      = "highBandwidth";
    inline constexpr const char* highCutFrequency   = "highCutFrequency";
    inline constexpr const char* highCutGain        = "highCutGain";
    inline constexpr const char* drive              = "drive";
    inline constexpr const char* output             = "output";
    inline constexpr const char* bypass             = "bypass";
}

class MyFirstPultecEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstPultecEQAudioProcessor();
    ~MyFirstPultecEQAudioProcessor() override;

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

    /** Magnitude of the current settings at one frequency, for the editor's
        curve. Reads the parameters and allocates nothing, but is meant for the
        message thread. */
    float getResponseDb (double frequency) const noexcept;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    struct Bands
    {
        double lowBoostHz  = 60.0;
        double lowCutHz    = 60.0;
        double highBoostHz = 10000.0;
        double highCutHz   = 10000.0;
    };

    Bands readBands() const noexcept;
    void applyCoefficients (bool resetState, int advanceBy) noexcept;
    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowBoostFrequencyParameter  = nullptr;
    std::atomic<float>* lowBoostGainParameter       = nullptr;
    std::atomic<float>* lowCutFrequencyParameter    = nullptr;
    std::atomic<float>* lowCutGainParameter         = nullptr;
    std::atomic<float>* highBoostFrequencyParameter = nullptr;
    std::atomic<float>* highBoostGainParameter      = nullptr;
    std::atomic<float>* highBandwidthParameter      = nullptr;
    std::atomic<float>* highCutFrequencyParameter   = nullptr;
    std::atomic<float>* highCutGainParameter        = nullptr;
    std::atomic<float>* driveParameter              = nullptr;
    std::atomic<float>* outputParameter             = nullptr;
    std::atomic<float>* bypassParameter             = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowBoost;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowCut;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighBoost;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighCut;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBandwidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One biquad per band per channel. A band at 0 dB is swapped to the exact
    // identity so a flat setting is a bit-exact pass-through.
    std::array<waives::dsp::Biquad, 2> lowBoostFilters;
    std::array<waives::dsp::Biquad, 2> lowCutFilters;
    std::array<waives::dsp::Biquad, 2> highBoostFilters;
    std::array<waives::dsp::Biquad, 2> highCutFilters;

    Bands currentBands;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstPultecEQAudioProcessor)
};
