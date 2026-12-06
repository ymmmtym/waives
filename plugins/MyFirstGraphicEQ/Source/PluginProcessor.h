#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>
#include <cstddef>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr std::array<const char*, 10> bands = {
        "band31", "band63", "band125", "band250", "band500",
        "band1k", "band2k", "band4k", "band8k", "band16k" };

    inline constexpr const char* output = "output";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstGraphicEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstGraphicEQAudioProcessor();
    ~MyFirstGraphicEQAudioProcessor() override;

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
    static constexpr std::size_t numBands = 10;

    /** ISO octave centres, the same frequencies a hardware graphic EQ uses. */
    static constexpr std::array<float, numBands> bandFrequencies = {
        31.5f, 63.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f };

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void applyBandCoefficients (std::size_t band, float gainDb) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::array<std::atomic<float>*, numBands> bandParameters {};
    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, numBands> smoothedBands;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One peaking biquad per band and channel; a flat band keeps identity
    // coefficients so the whole chain is an exact pass-through at 0 dB.
    std::array<std::array<waives::dsp::Biquad, 2>, numBands> filters;
    std::array<bool, numBands> bandIsFlat {};

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGraphicEQAudioProcessor)
};
