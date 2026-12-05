#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* pitch  = "pitch";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* output = "output";
    inline constexpr const char* bypass = "bypass";
}

/** Granular pitch shifter: two delay taps per channel, offset by half the
    window and crossfaded with complementary trapezoidal weights, so the delay
    ramps continuously and the gain never steps. */
class MyFirstPitchShifterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstPitchShifterAudioProcessor();
    ~MyFirstPitchShifterAudioProcessor() override;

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

    std::atomic<float>* pitchParameter  = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    waives::dsp::DelayLine delayLine;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRatio;

    // 0 at unison, 1 once the shift is audible. Blending the shifter in with
    // this instead of switching on the raw parameter keeps the two static taps
    // (a fixed comb at ratio 1) out of the output and avoids a click at 0.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedEngagement;

    // Position of the first read tap inside the window, 0..1. One phase for all
    // channels, so identical input stays identical and the image does not move.
    double windowPhase = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstPitchShifterAudioProcessor)
};
