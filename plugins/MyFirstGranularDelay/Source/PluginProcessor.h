#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* position = "position";
    inline constexpr const char* size     = "size";
    inline constexpr const char* density  = "density";
    inline constexpr const char* spray    = "spray";
    inline constexpr const char* pitch    = "pitch";
    inline constexpr const char* spread   = "spread";
    inline constexpr const char* feedback = "feedback";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstGranularDelayAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstGranularDelayAudioProcessor();
    ~MyFirstGranularDelayAudioProcessor() override;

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
    // One grain voice. The read position is a delay behind the write head, so
    // a grain playing back faster than unity walks that delay down over time.
    struct Grain
    {
        bool  active = false;
        float age = 0.0f;
        float length = 1.0f;
        float ratio = 1.0f;
        float gain = 1.0f;
        std::array<float, 2> startDelay { 0.0f, 0.0f };
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    void triggerGrain (float positionSamples, float spraySamples, float spreadSamples,
                       float grainLengthSamples, float ratio, float gain);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* positionParameter = nullptr;
    std::atomic<float>* sizeParameter     = nullptr;
    std::atomic<float>* densityParameter  = nullptr;
    std::atomic<float>* sprayParameter    = nullptr;
    std::atomic<float>* pitchParameter    = nullptr;
    std::atomic<float>* spreadParameter   = nullptr;
    std::atomic<float>* feedbackParameter = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    waives::dsp::DelayLine delayLine;

    // Fixed at prepare time: scheduling a grain must never allocate, so a
    // dense cloud steals the oldest voice instead of growing the pool.
    std::array<Grain, 32> grains;
    std::array<waives::dsp::Noise, 2> noise;
    std::array<float, 1025> windowTable {};

    float grainClock = 0.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGranularDelayAudioProcessor)
};
