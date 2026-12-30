#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

#include "WaivesDsp.h"

// Parameter IDs are part of saved sessions and automation, so they never change.
namespace ParamIDs
{
    inline constexpr const char* drive     = "drive";
    inline constexpr const char* character = "character";
    inline constexpr const char* weight    = "weight";
    inline constexpr const char* damping   = "damping";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Iron output-transformer colouration.

    Drive pushes the signal into an asymmetric core curve (odd harmonics from
    the symmetric part, even harmonics from the bias), Weight lifts the core
    resonance around 45 Hz, Damping rolls the top off like leakage inductance,
    and a short DC blocker removes the offset the asymmetric curve creates. */
class MyFirstTransformerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstTransformerAudioProcessor();
    ~MyFirstTransformerAudioProcessor() override;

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
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retune (float weightDb, float dampingPercent);
    float shapeSample (float sample, float evenAmount) const noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* driveParameter     = nullptr;
    std::atomic<float>* characterParameter = nullptr;
    std::atomic<float>* weightParameter    = nullptr;
    std::atomic<float>* dampingParameter   = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    std::array<waives::dsp::Biquad, 2> weightFilter;
    std::array<waives::dsp::Biquad, 2> dampingFilter;

    std::array<float, 2> dcInputState {};
    std::array<float, 2> dcOutputState {};

    float dcCoefficient = 0.0f;

    // tanh(bias) and its small-signal slope, so the biased curve is unity at
    // zero and contributes no offset when the input is silent.
    float evenOffset = 0.0f;
    float evenScale  = 1.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDriveGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedEven;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWeight;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDamping;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTransformerAudioProcessor)
};
