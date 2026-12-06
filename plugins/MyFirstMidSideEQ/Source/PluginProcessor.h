#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* midLow        = "midLow";
    inline constexpr const char* midHigh       = "midHigh";
    inline constexpr const char* sideLow       = "sideLow";
    inline constexpr const char* sideHigh      = "sideHigh";
    inline constexpr const char* midFrequency  = "midFrequency";
    inline constexpr const char* sideFrequency = "sideFrequency";
    inline constexpr const char* output        = "output";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMidSideEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMidSideEQAudioProcessor();
    ~MyFirstMidSideEQAudioProcessor() override;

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
    void applyCoefficients (float midLowDb, float midHighDb, float sideLowDb, float sideHighDb,
                            double midHz, double sideHz, bool resetState) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* midLowParameter        = nullptr;
    std::atomic<float>* midHighParameter       = nullptr;
    std::atomic<float>* sideLowParameter       = nullptr;
    std::atomic<float>* sideHighParameter      = nullptr;
    std::atomic<float>* midFrequencyParameter  = nullptr;
    std::atomic<float>* sideFrequencyParameter = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidLowDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidHighDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideLowDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideHighDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Mid and side are mono signals, so each role needs a single filter rather
    // than one per channel.
    waives::dsp::Biquad midLowShelf, midHighShelf;
    waives::dsp::Biquad sideLowShelf, sideHighShelf;

    double midFrequencyValue  = -1.0;
    double sideFrequencyValue = -1.0;

    // Set by applyCoefficients(): while every shelf is flat the M/S encode and
    // decode are skipped, which keeps a flat setting a bit-exact pass-through.
    bool shelvesFlat = true;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideEQAudioProcessor)
};
