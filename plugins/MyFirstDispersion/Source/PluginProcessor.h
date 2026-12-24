#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* frequency = "frequency";
    inline constexpr const char* spread    = "spread";
    inline constexpr const char* stages    = "stages";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Dispersion: the input runs through a cascade of first-order allpass filters
    whose cutoffs are spread geometrically around FREQUENCY. A first-order
    allpass passes every magnitude unchanged, so the plugin can only move energy
    in time (a frequency-dependent group delay). That smears transients and
    broadens the phase image without touching the level. */
class MyFirstDispersionAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDispersionAudioProcessor();
    ~MyFirstDispersionAudioProcessor() override;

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

    static constexpr int maxStages    = 12;
    static constexpr int maxChannels  = 2;
    static constexpr int controlChunk = 32;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCoefficients (float hertz);
    void resetStages();

    struct StageState
    {
        float x1 = 0.0f;
        float y1 = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* frequencyParameter = nullptr;
    std::atomic<float>* spreadParameter    = nullptr;
    std::atomic<float>* stagesParameter    = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedFrequency;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;

    // Shared by both channels: a coefficient only depends on its cutoff.
    std::array<float, (size_t) maxStages> coefficients { };

    std::array<std::array<StageState, (size_t) maxStages>, (size_t) maxChannels> stageStates { };

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDispersionAudioProcessor)
};
