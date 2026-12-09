#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate   = "rate";
    inline constexpr const char* depth  = "depth";
    inline constexpr const char* stereo = "stereo";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstVibratoAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstVibratoAudioProcessor();
    ~MyFirstVibratoAudioProcessor() override;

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
    /** Delay of the left channel for the sample processed last, so the editor
        can draw the modulation without recomputing the LFO. */
    float getCurrentDelayMilliseconds() const noexcept
    {
        return currentDelayMilliseconds.load (std::memory_order_relaxed);
    }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    static constexpr float maxDepthMilliseconds = 20.0f;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter   = nullptr;
    std::atomic<float>* depthParameter  = nullptr;
    std::atomic<float>* stereoParameter = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    // Only has to hold the largest modulation depth, not a musical delay time.
    waives::dsp::DelayLine delayLine;

    juce::SmoothedValue<float> smoothedDepthSamples;
    juce::SmoothedValue<float> smoothedMix;
    juce::SmoothedValue<float> smoothedPhaseOffset;

    double lfoPhase = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<float>  currentDelayMilliseconds { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVibratoAudioProcessor)
};
