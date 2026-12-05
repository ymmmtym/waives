#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* cutoff     = "cutoff";
    inline constexpr const char* resonance  = "resonance";
    inline constexpr const char* filterType = "filterType";
    inline constexpr const char* envAmount  = "envAmount";
    inline constexpr const char* envAttack  = "envAttack";
    inline constexpr const char* envRelease = "envRelease";
    inline constexpr const char* lfoRate    = "lfoRate";
    inline constexpr const char* lfoDepth   = "lfoDepth";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* output     = "output";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstAutoFilterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoFilterAudioProcessor();
    ~MyFirstAutoFilterAudioProcessor() override;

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
    /** Peak envelope value since the last call, in 0..1. Reading it clears it,
        so the editor's timer owns the meter ballistics. */
    float getEnvelopeLevel() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void applyFilterType (int index);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* cutoffParameter     = nullptr;
    std::atomic<float>* resonanceParameter  = nullptr;
    std::atomic<float>* filterTypeParameter = nullptr;
    std::atomic<float>* envAmountParameter  = nullptr;
    std::atomic<float>* envAttackParameter  = nullptr;
    std::atomic<float>* envReleaseParameter = nullptr;
    std::atomic<float>* lfoRateParameter    = nullptr;
    std::atomic<float>* lfoDepthParameter   = nullptr;
    std::atomic<float>* mixParameter        = nullptr;
    std::atomic<float>* outputParameter     = nullptr;
    std::atomic<float>* bypassParameter     = nullptr;

    // Gains are smoothed as linear values so a knob move ramps instead of
    // stepping, and so the bypass crossfade is sample-accurate.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    juce::dsp::StateVariableTPTFilter<float> filter;
    int currentFilterType = -1;

    // Envelope follower and LFO phase are shared by both channels, so the
    // filter stays centred while the stereo image does not wander.
    float envelope = 0.0f;
    float lfoPhase = 0.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> envelopePeak { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoFilterAudioProcessor)
};
