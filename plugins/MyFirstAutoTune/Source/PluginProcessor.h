#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "AutoTuneDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* amount  = "amount";
    inline constexpr const char* retune  = "retune";
    inline constexpr const char* key     = "key";
    inline constexpr const char* scale   = "scale";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* output  = "output";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstAutoTuneAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoTuneAudioProcessor();
    ~MyFirstAutoTuneAudioProcessor() override;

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
    /** Frequency the tracker last locked onto, or 0 when it has no reading. */
    double getDetectedFrequency() const noexcept
    {
        return detectedFrequency.load (std::memory_order_relaxed);
    }

    /** Correction being applied right now, in cents (negative = down). */
    float getAppliedCents() const noexcept
    {
        return appliedCents.load (std::memory_order_relaxed);
    }

    double getCurrentSampleRate() const noexcept
    {
        return currentSampleRate.load (std::memory_order_relaxed);
    }

    int getCurrentBlockSize() const noexcept
    {
        return currentBlockSize.load (std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* amountParameter  = nullptr;
    std::atomic<float>* retuneParameter  = nullptr;
    std::atomic<float>* keyParameter     = nullptr;
    std::atomic<float>* scaleParameter   = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    waives::autotune::PitchTracker tracker;
    waives::autotune::Shifter shifter;

    juce::AudioBuffer<float> monoBuffer;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedEngagement;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> detectedFrequency { 0.0 };
    std::atomic<float>  appliedCents      { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoTuneAudioProcessor)
};
