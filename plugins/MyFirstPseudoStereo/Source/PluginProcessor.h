#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* delay  = "delay";
    inline constexpr const char* width  = "width";
    inline constexpr const char* lowCut = "lowCut";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

/** Pseudo-stereo widener for mono (or narrow) material.

    The side signal is a delayed copy of the high-passed mid, added to the left
    channel and subtracted from the right. Because both channels receive the
    same value with opposite signs, summing them cancels it exactly: the mono
    fold-down is the dry input, so widening never combs the mono mix. */
class MyFirstPseudoStereoAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstPseudoStereoAudioProcessor();
    ~MyFirstPseudoStereoAudioProcessor() override;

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
    void updateHighPass (double sampleRate);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* delayParameter  = nullptr;
    std::atomic<float>* widthParameter  = nullptr;
    std::atomic<float>* lowCutParameter = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    // Mono: the side is derived from the mid, so one line and one filter are
    // all the state the effect needs.
    waives::dsp::DelayLine delayLine;
    waives::dsp::Biquad    highPass;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDelay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstPseudoStereoAudioProcessor)
};
