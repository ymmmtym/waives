#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <memory>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* attack  = "attack";
    inline constexpr const char* sustain = "sustain";
    inline constexpr const char* mix     = "mix";
    inline constexpr const char* output  = "output";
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
    // Written by the audio thread, read by the editor's timer.
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    /** Peak of the last block, per channel, in linear gain. The editor reads
        this to draw the meter and applies its own decay. */
    float getMeterLevel (int channel) const noexcept;

    /** Applies one of the factory presets (see getProgramName()). */
    void applyFactoryPreset (int index);

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // A one-pole peak follower. The attack coefficient is used while the
    // signal rises, the release coefficient while it falls.
    struct Envelope
    {
        float value = 0.0f;

        float follow (float rectified, float attackCoefficient, float releaseCoefficient) noexcept
        {
            const auto coefficient = rectified > value ? attackCoefficient : releaseCoefficient;
            value = coefficient * value + (1.0f - coefficient) * rectified;
            return value;
        }

        void reset() noexcept { value = 0.0f; }
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* attackParameter  = nullptr;
    std::atomic<float>* sustainParameter = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAttack;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSustain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Detector time constants, derived from the sample rate in prepareToPlay().
    float fastAttackCoefficient  = 0.0f;
    float fastReleaseCoefficient = 0.0f;
    float slowAttackCoefficient  = 0.0f;
    float slowReleaseCoefficient = 0.0f;

    // One detector pair for the whole signal: linking the channels keeps the
    // stereo image from moving when only one side has a transient.
    Envelope fastEnvelope;
    Envelope slowEnvelope;

    std::atomic<int>    currentProgram { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<bool>   hostBypassRequested { false };
    std::atomic<int>    currentBlockSize { 0 };
    std::atomic<int>    activeChannels { 0 };

    mutable std::array<std::atomic<float>, 2> meterLevels { { { 0.0f }, { 0.0f } } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTransientShaperAudioProcessor)
};
