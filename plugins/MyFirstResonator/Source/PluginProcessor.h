#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* tune       = "tune";
    inline constexpr const char* decay      = "decay";
    inline constexpr const char* damping    = "damping";
    inline constexpr const char* brightness = "brightness";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* output     = "output";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstResonatorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstResonatorAudioProcessor();
    ~MyFirstResonatorAudioProcessor() override;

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

    static constexpr int numPartials = 3;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void applyTuning (float tuneHz, float decayMs, float dampingPercent,
                      float brightnessPercent) noexcept;
    void resetResonators() noexcept;

    struct Resonator
    {
        waives::dsp::DelayLine line;
        float dampingState = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* tuneParameter       = nullptr;
    std::atomic<float>* decayParameter      = nullptr;
    std::atomic<float>* dampingParameter    = nullptr;
    std::atomic<float>* brightnessParameter = nullptr;
    std::atomic<float>* mixParameter        = nullptr;
    std::atomic<float>* outputParameter     = nullptr;
    std::atomic<float>* bypassParameter     = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBypass;

    // [channel][partial]. Each line is single channel because a resonator's
    // feedback must stay inside its own channel.
    std::array<std::array<Resonator, numPartials>, 2> resonators;

    // A 20 Hz high-pass keeps DC and rumble from being amplified by the comb.
    std::array<waives::dsp::Biquad, 2> dcBlockers;

    std::array<float, numPartials> delaySamples {};
    std::array<float, numPartials> feedbackGain {};
    std::array<float, numPartials> partialGain {};
    float dampingCoefficient = 0.5f;

    float tunedFrequency = -1.0f;
    float tunedDecay     = -1.0f;
    float tunedDamping   = -1.0f;
    float tunedBrightness = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstResonatorAudioProcessor)
};
