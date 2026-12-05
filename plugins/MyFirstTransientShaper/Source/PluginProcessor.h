#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* attack  = "attack";
    inline constexpr const char* sustain = "sustain";
    inline constexpr const char* speed   = "speed";
    inline constexpr const char* output  = "output";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstTransientShaperAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstTransientShaperAudioProcessor();
    ~MyFirstTransientShaperAudioProcessor() override;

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
    /** Largest shaping gain since the last call, in positive decibels. Reading
        it clears it, so the editor's timer owns the meter ballistics. */
    float getPeakShapingDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* attackParameter  = nullptr;
    std::atomic<float>* sustainParameter = nullptr;
    std::atomic<float>* speedParameter   = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    // The shaping exponent moves with the knobs, so it ramps instead of
    // stepping; the output gain and the dry/wet blend ramp the same way.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedShaping;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One detector for both channels, so the stereo image does not move.
    float fastEnvelope = 0.0f;
    float slowEnvelope = 0.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> peakShapingDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTransientShaperAudioProcessor)
};
