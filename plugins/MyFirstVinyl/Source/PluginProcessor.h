#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

#include "WaivesDsp.h"

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* wow     = "wow";
    inline constexpr const char* flutter = "flutter";
    inline constexpr const char* crackle = "crackle";
    inline constexpr const char* hiss    = "hiss";
    inline constexpr const char* rumble  = "rumble";
    inline constexpr const char* tone    = "tone";
    inline constexpr const char* output  = "output";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstVinylAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstVinylAudioProcessor();
    ~MyFirstVinylAudioProcessor() override;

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
    void resetPlaybackState() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* wowParameter     = nullptr;
    std::atomic<float>* flutterParameter = nullptr;
    std::atomic<float>* crackleParameter = nullptr;
    std::atomic<float>* hissParameter    = nullptr;
    std::atomic<float>* rumbleParameter  = nullptr;
    std::atomic<float>* toneParameter    = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWow;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedFlutter;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedCrackle;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHiss;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRumble;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTone;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The modulated playback head. Only prepareToPlay() allocates it.
    waives::dsp::DelayLine delayLine;

    std::array<waives::dsp::Biquad, 2> toneFilters;
    std::array<waives::dsp::Biquad, 2> hissFilters;
    waives::dsp::Coefficients hissCoefficients { waives::dsp::identity() };

    // Per-channel generators, so the left and right surface noise never line up.
    std::array<waives::dsp::Noise, 2> hissNoise;
    std::array<waives::dsp::Noise, 2> crackleNoise;
    waives::dsp::Noise rumbleNoise;
    waives::dsp::Noise driftNoise;

    std::array<float, 2> crackleValue { 0.0f, 0.0f };
    std::array<float, 2> crackleDecay { 0.0f, 0.0f };
    std::array<int, 2>   crackleRemaining { 0, 0 };
    std::array<float, 2> rumbleState { 0.0f, 0.0f };

    double wowPhase = 0.0;
    double flutterPhase = 0.0;
    double wowIncrement = 0.0;
    double flutterIncrement = 0.0;

    // Slow random speed drift on top of the periodic wow, like a worn bearing.
    float drift = 0.0f;
    float driftTarget = 0.0f;
    int driftCounter = 0;

    float rumbleCoefficient = 0.0f;

    int coefficientCounter = 0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVinylAudioProcessor)
};
