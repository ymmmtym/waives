#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* interval1 = "interval1";
    inline constexpr const char* level1    = "level1";
    inline constexpr const char* interval2 = "interval2";
    inline constexpr const char* level2    = "level2";
    inline constexpr const char* dry       = "dry";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Two independent granular voices over one delay line. Each voice has its own
    interval, read phase and level, so a single input becomes a two-part harmony
    with the dry signal left intact. */
class MyFirstHarmonizerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstHarmonizerAudioProcessor();
    ~MyFirstHarmonizerAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* interval1Parameter = nullptr;
    std::atomic<float>* level1Parameter    = nullptr;
    std::atomic<float>* interval2Parameter = nullptr;
    std::atomic<float>* level2Parameter    = nullptr;
    std::atomic<float>* dryParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    waives::dsp::DelayLine delayLine;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDryLevel;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevel1;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevel2;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRatio1;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRatio2;

    // 0 at unison, 1 once the shift is audible. Blending the shifter in with
    // this keeps the two static taps (a fixed comb at ratio 1) out of the
    // output and avoids a click at 0.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedEngagement1;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedEngagement2;

    // One read phase per voice, shared by every channel so a centred source
    // stays centred.
    double windowPhase1 = 0.0;
    double windowPhase2 = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstHarmonizerAudioProcessor)
};
