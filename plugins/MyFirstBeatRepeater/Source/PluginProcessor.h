#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <cstdint>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate    = "rate";
    inline constexpr const char* repeats = "repeats";
    inline constexpr const char* chance  = "chance";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* output  = "output";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstBeatRepeaterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstBeatRepeaterAudioProcessor();
    ~MyFirstBeatRepeaterAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;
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
    bool  isEngaged() const noexcept { return engagedFlag.load (std::memory_order_relaxed); }
    float getWetGain() const noexcept { return currentWet.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void resetLoopState() noexcept;
    float nextRandom() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter    = nullptr;
    std::atomic<float>* repeatsParameter = nullptr;
    std::atomic<float>* chanceParameter  = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    // A per-sample ramp rather than SmoothedValue: the target changes when a
    // loop ends, and the release fade has to be exactly as long as the loop
    // tail so the last looped sample is already silent when it is dropped.
    float wetGain = 0.0f;
    float wetStep = 1.0f;
    int   fadeSamples = 1;

    // Both buffers are sized in prepareToPlay(); the audio thread only memcpy()s.
    std::vector<float> historyLeft, historyRight;
    std::vector<float> loopLeft, loopRight;

    int historySize  = 0;
    int writeIndex   = 0;
    int historyFill  = 0;
    int maxSliceSize = 0;

    int  loopLength       = 0;
    int  loopPosition     = 0;
    int  samplesRemaining = 0;
    bool engaged          = false;


    double gridPhase = 0.0;   // beats into the current grid cell
    double lastBpm   = 120.0;
    std::uint32_t rngState = 0x9e3779b9u;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentWet        { 0.0f };
    std::atomic<bool>   engagedFlag       { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstBeatRepeaterAudioProcessor)
};
