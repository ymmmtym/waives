#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate      = "rate";
    inline constexpr const char* depth     = "depth";
    inline constexpr const char* doppler   = "doppler";
    inline constexpr const char* crossover = "crossover";
    inline constexpr const char* width     = "width";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Rotary speaker: a two-way rotor (horn + drum) with amplitude modulation and
    Doppler pitch shift, summed from two virtual microphones. */
class MyFirstRotarySpeakerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstRotarySpeakerAudioProcessor();
    ~MyFirstRotarySpeakerAudioProcessor() override;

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

    std::atomic<float>* rateParameter      = nullptr;
    std::atomic<float>* depthParameter     = nullptr;
    std::atomic<float>* dopplerParameter   = nullptr;
    std::atomic<float>* crossoverParameter = nullptr;
    std::atomic<float>* widthParameter     = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    // One line per rotor; the horn and the drum turn at different speeds, so
    // their Doppler delays are independent.
    waives::dsp::DelayLine hornDelay;
    waives::dsp::DelayLine drumDelay;

    // Two cascaded biquads per band and channel make a fourth-order
    // Linkwitz-Riley split.
    static constexpr int maxChannels = 2;
    std::array<waives::dsp::Biquad, maxChannels> lowPassA;
    std::array<waives::dsp::Biquad, maxChannels> lowPassB;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRate;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDepth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDoppler;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;

    double hornPhase = 0.0;
    double drumPhase = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstRotarySpeakerAudioProcessor)
};
