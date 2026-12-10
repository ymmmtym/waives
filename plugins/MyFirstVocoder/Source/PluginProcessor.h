#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* carrier = "carrier";
    inline constexpr const char* pitch   = "pitch";
    inline constexpr const char* attack  = "attack";
    inline constexpr const char* release = "release";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* output  = "output";
    inline constexpr const char* bypass  = "bypass";
}

/** Channel vocoder with an internal carrier. The modulator's band envelopes are
    applied to a saw, square or noise carrier, so a voice or drum loop becomes a
    robotic, pitched version of itself without needing a side-chain input. */
class MyFirstVocoderAudioProcessor final : public juce::AudioProcessor
{
public:
    static constexpr int numBands = 20;

    MyFirstVocoderAudioProcessor();
    ~MyFirstVocoderAudioProcessor() override;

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
    static constexpr int maxChannels = 2;

    struct BandState
    {
        waives::dsp::Biquad modulatorFilter;
        waives::dsp::Biquad carrierFilter;
        float modulatorEnvelope = 0.0f;
        float carrierEnvelope   = 0.0f;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* carrierParameter = nullptr;
    std::atomic<float>* pitchParameter   = nullptr;
    std::atomic<float>* attackParameter  = nullptr;
    std::atomic<float>* releaseParameter = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    std::array<waives::dsp::Coefficients, numBands> bandCoefficients {};

    // One filter pair and two envelope followers per band and channel. The
    // whole bank is fixed-size so processing never allocates.
    std::array<std::array<BandState, numBands>, maxChannels> bands {};

    std::array<waives::dsp::Noise, maxChannels> noiseGenerators {};

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPitch;

    double oscillatorPhase = 0.0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVocoderAudioProcessor)
};
