#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* waveform  = "waveform";
    inline constexpr const char* frequency = "frequency";
    inline constexpr const char* level     = "level";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstToneGeneratorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstToneGeneratorAudioProcessor();
    ~MyFirstToneGeneratorAudioProcessor() override;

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
    enum Waveform { sine = 0, whiteNoise = 1, pinkNoise = 2 };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    // Paul Kellet's seven-pole pink noise approximation, one instance per
    // channel so the two sides are decorrelated.
    struct PinkFilter
    {
        float process (float white) noexcept;
        float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f, b3 = 0.0f,
              b4 = 0.0f, b5 = 0.0f, b6 = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* waveformParameter  = nullptr;
    std::atomic<float>* frequencyParameter = nullptr;
    std::atomic<float>* levelParameter     = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    std::array<waives::dsp::Noise, 2> noiseGenerators;
    std::array<PinkFilter, 2> pinkFilters;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedFrequency;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    double oscillatorPhase = 0.0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstToneGeneratorAudioProcessor)
};
