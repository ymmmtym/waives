#pragma once

#include "AutoGain.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* target  = "target";
    inline constexpr const char* maxGain = "maxGain";
    inline constexpr const char* gate    = "gate";
    inline constexpr const char* attack  = "attack";
    inline constexpr const char* release = "release";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstAutoGainAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoGainAudioProcessor();
    ~MyFirstAutoGainAudioProcessor() override;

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
    /** The gain the leveler is applying right now, in decibels. */
    float getCurrentGainDb() const noexcept
    {
        return currentGainDb.load (std::memory_order_relaxed);
    }

    /** The measured input level, in dBFS RMS. */
    float getInputLevelDb() const noexcept
    {
        return inputLevelDb.load (std::memory_order_relaxed);
    }

    double getCurrentSampleRate() const noexcept
    {
        return currentSampleRate.load (std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* targetParameter  = nullptr;
    std::atomic<float>* maxGainParameter = nullptr;
    std::atomic<float>* gateParameter    = nullptr;
    std::atomic<float>* attackParameter  = nullptr;
    std::atomic<float>* releaseParameter = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    waives::dsp::AutoGain autoGain;

    // Mix is smoothed so a knob move ramps instead of stepping; the bypass
    // crossfade rides the same value.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentGainDb { 0.0f };
    std::atomic<float>  inputLevelDb { -120.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoGainAudioProcessor)
};
