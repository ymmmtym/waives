#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* decay     = "decay";
    inline constexpr const char* damping   = "damping";
    inline constexpr const char* predelay  = "predelay";
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* hold      = "hold";
    inline constexpr const char* release   = "release";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstGatedReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstGatedReverbAudioProcessor();
    ~MyFirstGatedReverbAudioProcessor() override;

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
    /** True while the gate is more than half open; the editor polls it. */
    bool isGateOpen() const noexcept { return gateOpen.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    // Four combs and two all-passes per side. The right-hand network uses
    // slightly longer delays, which decorrelates the two channels.
    static constexpr int numCombsPerSide = 4;
    static constexpr int numAllPassesPerSide = 2;
    static constexpr int numCombs = numCombsPerSide * 2;
    static constexpr int numAllPasses = numAllPassesPerSide * 2;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retuneCombs (double sampleRate, float decaySeconds);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* decayParameter     = nullptr;
    std::atomic<float>* dampingParameter   = nullptr;
    std::atomic<float>* predelayParameter  = nullptr;
    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* holdParameter      = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPredelay;

    waives::dsp::DelayLine predelayLines;
    waives::dsp::DelayLine combLines;
    waives::dsp::DelayLine allPassLines;

    std::array<float, numCombs> combDelays {};
    std::array<float, numAllPasses> allPassDelays {};
    std::array<float, numCombs> combFeedback {};
    std::array<float, numCombs> dampingState {};

    waives::dsp::Biquad dcBlockerLeft;
    waives::dsp::Biquad dcBlockerRight;

    // Gate state: a peak follower on the input drives the open/close decision,
    // and the gain itself ramps linearly so the cut never clicks.
    float detectorEnvelope = 0.0f;
    float gateGain = 0.0f;
    int   holdSamplesRemaining = 0;

    float lastRetuneDecay = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<bool>   gateOpen          { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGatedReverbAudioProcessor)
};
