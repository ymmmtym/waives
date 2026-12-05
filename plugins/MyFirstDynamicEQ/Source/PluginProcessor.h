#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* frequency = "frequency";
    inline constexpr const char* q         = "q";
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* ratio     = "ratio";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* range     = "range";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstDynamicEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDynamicEQAudioProcessor();
    ~MyFirstDynamicEQAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* frequencyParameter = nullptr;
    std::atomic<float>* qParameter         = nullptr;
    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* ratioParameter     = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* rangeParameter     = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    // Mono/stereo only, so a fixed pair covers every supported layout.
    std::array<waives::dsp::Biquad, 2> detectorFilters;
    std::array<waives::dsp::Biquad, 2> bellFilters;

    // Detector envelope as a linear peak, shared by both channels so the
    // stereo image does not shift when only one side is loud.
    float detectorEnvelope = 0.0f;

    // While the reduction is zero the bell is bypassed entirely, which keeps a
    // quiet signal bit-exact instead of merely close to the input.
    bool bellActive = false;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> gainReductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDynamicEQAudioProcessor)
};
