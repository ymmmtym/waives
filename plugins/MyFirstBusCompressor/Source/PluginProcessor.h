#pragma once

#include "CompressorElements.h"
#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold  = "threshold";
    inline constexpr const char* ratio      = "ratio";
    inline constexpr const char* attack     = "attack";
    inline constexpr const char* release    = "release";
    inline constexpr const char* knee       = "knee";
    inline constexpr const char* sidechain  = "sidechain";
    inline constexpr const char* makeup     = "makeup";
    inline constexpr const char* mix        = "mix";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstBusCompressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstBusCompressorAudioProcessor();
    ~MyFirstBusCompressorAudioProcessor() override;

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
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    /** Largest gain reduction of the last block, in dB. Reading it clears it,
        so the editor's timer takes the value exactly once. */
    float getGainReductionDb() const noexcept;

    /** Peak of the last block, per channel, in linear gain. */
    float getMeterLevel (int channel) const noexcept;

    /** Applies one of the factory presets (see getProgramName()). */
    void applyFactoryPreset (int index);

    //==========================================================================
    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void snapSmoothersToTargets() noexcept;
    void updateSidechainCoefficients() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* ratioParameter     = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* kneeParameter      = nullptr;
    std::atomic<float>* sidechainParameter = nullptr;
    std::atomic<float>* makeupParameter    = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedThreshold;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRatio;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedKnee;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMakeup;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Attack and release are retuned only when they actually move, so a static
    // session does no exp() work on the audio thread.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedAttack;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedRelease;

    waives::compressor::PeakDetector detector;
    std::array<waives::dsp::Biquad, 2> sidechainFilters;

    float currentSidechainHz = 0.0f;

    std::atomic<int>    currentProgram { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<bool>   hostBypassRequested { false };
    std::atomic<int>    currentBlockSize { 0 };
    std::atomic<int>    activeChannels { 0 };

    // Mutable because reading consumes them, like getMeterLevel().
    mutable std::atomic<float> gainReduction { 0.0f };
    mutable std::array<std::atomic<float>, 2> meterLevels { { { 0.0f }, { 0.0f } } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstBusCompressorAudioProcessor)
};
