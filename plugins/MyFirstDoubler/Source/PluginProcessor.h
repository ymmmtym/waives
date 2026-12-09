#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* time   = "time";
    inline constexpr const char* spread = "spread";
    inline constexpr const char* drift  = "drift";
    inline constexpr const char* rate   = "rate";
    inline constexpr const char* tone   = "tone";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstDoublerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDoublerAudioProcessor();
    ~MyFirstDoublerAudioProcessor() override;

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
    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void readSmoothedTargets (bool bypassed);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* timeParameter   = nullptr;
    std::atomic<float>* spreadParameter = nullptr;
    std::atomic<float>* driftParameter  = nullptr;
    std::atomic<float>* rateParameter   = nullptr;
    std::atomic<float>* toneParameter   = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    // Delay time, spread, drift and mix all move during a block; smoothing
    // keeps a knob move from stepping the read position.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBaseSamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSpreadSamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDriftSamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedToneHertz;

    juce::AudioBuffer<float> delayBuffer;
    int maxDelaySamples = 0;
    int writeIndex = 0;

    // Per-channel one-pole low-pass on the wet taps, emulating the darker tone
    // of a second take.
    std::array<float, 2> toneState { 0.0f, 0.0f };
    float toneCoefficient = 1.0f;
    int toneUpdateCounter = 0;

    // Shared LFO phase; each channel reads it with a small offset so the two
    // delays never drift in lockstep.
    double lfoPhase = 0.0;

    double currentSampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDoublerAudioProcessor)
};
