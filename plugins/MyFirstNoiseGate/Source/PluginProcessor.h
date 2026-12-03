#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

#include "WaivesDsp.h"

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold  = "threshold";
    inline constexpr const char* hysteresis = "hysteresis";
    inline constexpr const char* attack     = "attack";
    inline constexpr const char* hold       = "hold";
    inline constexpr const char* release    = "release";
    inline constexpr const char* range      = "range";
    inline constexpr const char* sidechain  = "sidechain";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstNoiseGateAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstNoiseGateAudioProcessor();
    ~MyFirstNoiseGateAudioProcessor() override;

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
    /** Peak attenuation since the last call, in positive decibels. Reading it
        clears it, so the editor's timer owns the meter ballistics. */
    float getAttenuationDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter  = nullptr;
    std::atomic<float>* hysteresisParameter = nullptr;
    std::atomic<float>* attackParameter     = nullptr;
    std::atomic<float>* holdParameter       = nullptr;
    std::atomic<float>* releaseParameter    = nullptr;
    std::atomic<float>* rangeParameter      = nullptr;
    std::atomic<float>* sidechainParameter  = nullptr;
    std::atomic<float>* mixParameter        = nullptr;
    std::atomic<float>* bypassParameter     = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The gate gain is one value shared by every channel, so stereo stays
    // linked. A one-pole envelope shapes it with the attack / release times.
    float gateGain = 1.0f;
    float detectorEnvelope = 0.0f;
    bool  gateOpen = false;
    int   holdCounter = 0;

    // Detector-only high-pass so rumble does not open the gate. Two channels is
    // the maximum the bus layout accepts.
    std::array<waives::dsp::Biquad, 2> sidechainFilters;
    float sidechainFrequency = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> attenuationPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstNoiseGateAudioProcessor)
};
