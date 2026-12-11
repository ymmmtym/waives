#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* time     = "time";
    inline constexpr const char* feedback = "feedback";
    inline constexpr const char* spread   = "spread";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstReverseDelayAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstReverseDelayAudioProcessor();
    ~MyFirstReverseDelayAudioProcessor() override;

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

    std::atomic<float>* timeParameter     = nullptr;
    std::atomic<float>* feedbackParameter = nullptr;
    std::atomic<float>* spreadParameter   = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // One line per channel. A reverse sweep reads from twice the window length
    // in the past, so the line holds three windows (see prepareToPlay()).
    std::array<waives::dsp::DelayLine, 2> delayLines;

    // Counts through one reverse window; both taps derive their read offset
    // from it, so no allocation or interpolation is needed per sample.
    int reverseCounter = 0;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDelaySamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSpread;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstReverseDelayAudioProcessor)
};
