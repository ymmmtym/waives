#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* predelay = "predelay";
    inline constexpr const char* decay    = "decay";
    inline constexpr const char* damping  = "damping";
    inline constexpr const char* shimmer  = "shimmer";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* output   = "output";
    inline constexpr const char* bypass   = "bypass";
}

/** Shimmer reverb: a four-line FDN plus a granular octave-up shifter in the
    feedback path. Each regeneration adds a higher octave, which is what turns
    an ordinary tail into the bright, cascading shimmer sound. */
class MyFirstShimmerReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstShimmerReverbAudioProcessor();
    ~MyFirstShimmerReverbAudioProcessor() override;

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
    static constexpr int numLines = 4;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retune (double sampleRate, float decaySeconds);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* predelayParameter = nullptr;
    std::atomic<float>* decayParameter    = nullptr;
    std::atomic<float>* dampingParameter  = nullptr;
    std::atomic<float>* shimmerParameter  = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* outputParameter   = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPredelay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDecay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDampingCoefficient;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedShimmer;

    waives::dsp::DelayLine preDelayLine;
    waives::dsp::DelayLine fdnLines;
    waives::dsp::DelayLine shimmerLine;

    std::array<float, numLines> dampingState {};
    std::array<float, numLines> lineLengths {};
    std::array<float, numLines> feedbackGains {};

    // Used to normalise the shimmer feedback so the loop gain stays below one
    // whatever the decay setting is.
    float meanFeedbackGain = 0.0f;
    float lastRetuneDecay  = -1.0f;

    // 0..1 position of the first granular tap; one phase for all channels.
    double shimmerPhase = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstShimmerReverbAudioProcessor)
};
