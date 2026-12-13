#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* tap1Time  = "tap1Time";
    inline constexpr const char* tap1Level = "tap1Level";
    inline constexpr const char* tap1Pan   = "tap1Pan";
    inline constexpr const char* tap2Time  = "tap2Time";
    inline constexpr const char* tap2Level = "tap2Level";
    inline constexpr const char* tap2Pan   = "tap2Pan";
    inline constexpr const char* tap3Time  = "tap3Time";
    inline constexpr const char* tap3Level = "tap3Level";
    inline constexpr const char* tap3Pan   = "tap3Pan";
    inline constexpr const char* tap4Time  = "tap4Time";
    inline constexpr const char* tap4Level = "tap4Level";
    inline constexpr const char* tap4Pan   = "tap4Pan";
    inline constexpr const char* feedback  = "feedback";
    inline constexpr const char* lowCut    = "lowCut";
    inline constexpr const char* highCut   = "highCut";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstMultiTapDelayAudioProcessor final : public juce::AudioProcessor
{
public:
    static constexpr size_t numTaps = 4;

    MyFirstMultiTapDelayAudioProcessor();
    ~MyFirstMultiTapDelayAudioProcessor() override;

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
    float tapDelaySamples (size_t tap, double sampleRate, int capacity) const;

    juce::AudioProcessorValueTreeState apvts;

    std::array<std::atomic<float>*, numTaps> timeParameters  {};
    std::array<std::atomic<float>*, numTaps> levelParameters {};
    std::array<std::atomic<float>*, numTaps> panParameters   {};

    std::atomic<float>* feedbackParameter = nullptr;
    std::atomic<float>* lowCutParameter   = nullptr;
    std::atomic<float>* highCutParameter  = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // One single-channel line per side; every tap reads the same history.
    std::array<waives::dsp::DelayLine, 2> delayLines;
    std::array<waives::dsp::Biquad, 2> highPassFilters;
    std::array<waives::dsp::Biquad, 2> lowPassFilters;

    // Smoothed so dragging a tap time bends its echo instead of clicking.
    std::array<juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>, numTaps>
        smoothedTapSamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultiTapDelayAudioProcessor)
};
