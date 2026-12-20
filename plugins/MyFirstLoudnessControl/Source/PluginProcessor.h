#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* volume = "volume";
    inline constexpr const char* amount = "amount";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstLoudnessControlAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstLoudnessControlAudioProcessor();
    ~MyFirstLoudnessControlAudioProcessor() override;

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
    void updateShelves (float volumeDb, float amountPercent) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* volumeParameter = nullptr;
    std::atomic<float>* amountParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    // One low and one high shelf per channel. Both shelves are always run so a
    // return to 0 dB can swap in identity coefficients without a click.
    std::array<waives::dsp::Biquad, 2> lowShelfFilters;
    std::array<waives::dsp::Biquad, 2> highShelfFilters;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedVolumeDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    float lastLowGainDb  = -1.0f;
    float lastHighGainDb = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLoudnessControlAudioProcessor)
};
