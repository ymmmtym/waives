#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* decay   = "decay";
    inline constexpr const char* damping = "damping";
    inline constexpr const char* tension = "tension";
    inline constexpr const char* drive   = "drive";
    inline constexpr const char* width   = "width";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstSpringReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpringReverbAudioProcessor();
    ~MyFirstSpringReverbAudioProcessor() override;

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
    /** Peak wet level since the last call, in dBFS. Reading it clears it, so
        the editor's timer owns the meter ballistics. */
    float getWetLevelDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static constexpr int numSprings   = 4;
    static constexpr int numAllPasses = 6;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retune (double sampleRate, float tension, float decaySeconds);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* decayParameter   = nullptr;
    std::atomic<float>* dampingParameter = nullptr;
    std::atomic<float>* tensionParameter = nullptr;
    std::atomic<float>* driveParameter   = nullptr;
    std::atomic<float>* widthParameter   = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTension;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDecay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDamping;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDrive;

    waives::dsp::DelayLine springLines;
    waives::dsp::DelayLine allPassLines;

    std::array<float, numAllPasses> allPassDelays {};
    std::array<float, numSprings> dampingState {};
    std::array<float, numSprings> dcState {};
    std::array<float, numSprings> dcPrevious {};
    std::array<float, numSprings> feedbackGains {};

    float lastRetuneTension = -1.0f;
    float lastRetuneDecay   = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> wetLevelPeakDb { -120.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpringReverbAudioProcessor)
};
