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
    inline constexpr const char* size     = "size";
    inline constexpr const char* width    = "width";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstReverbAudioProcessor();
    ~MyFirstReverbAudioProcessor() override;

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
    static constexpr int numLines = 8;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retune (double sampleRate, float size, float decaySeconds);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* predelayParameter = nullptr;
    std::atomic<float>* decayParameter    = nullptr;
    std::atomic<float>* dampingParameter  = nullptr;
    std::atomic<float>* sizeParameter     = nullptr;
    std::atomic<float>* widthParameter    = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // Smoothed as a linear blend so bypass and mix moves ramp instead of step.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSize;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDecay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPredelay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDampingCoefficient;

    waives::dsp::DelayLine predelayLine;
    waives::dsp::DelayLine fdnLines;

    std::array<float, numLines> dampingState {};
    std::array<float, numLines> lineLengths {};
    std::array<float, numLines> feedbackGains {};

    float lastRetuneSize  = -1.0f;
    float lastRetuneDecay = -1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> wetLevelPeakDb { -120.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstReverbAudioProcessor)
};
