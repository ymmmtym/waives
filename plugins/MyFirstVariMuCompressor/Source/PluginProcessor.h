#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* ratio     = "ratio";
    inline constexpr const char* knee      = "knee";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* bias      = "bias";
    inline constexpr const char* sidechain = "sidechain";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Variable-mu tube compressor: a wide soft knee, a dual-stage release and an
    asymmetric bias stage that adds the even harmonics of the tube stage. */
class MyFirstVariMuCompressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstVariMuCompressorAudioProcessor();
    ~MyFirstVariMuCompressorAudioProcessor() override;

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

    /** Peak gain reduction since the last call, in dB. Reading clears it. */
    float readGainReductionDb() noexcept { return gainReductionPeakDb.exchange (0.0f); }

    /** Gain reduction of the most recent sample, in dB. Not cleared by reads. */
    float getCurrentGainReductionDb() const noexcept
    {
        return currentGainReductionDb.load (std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCoefficients (double sampleRate, float attackMs, float releaseMs,
                             float sidechainHz) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* ratioParameter     = nullptr;
    std::atomic<float>* kneeParameter      = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* biasParameter      = nullptr;
    std::atomic<float>* sidechainParameter = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedBias;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAttackMs;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedReleaseMs;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSidechainHz;

    std::array<waives::dsp::Biquad, 2> detectorHighPass;

    float detector = 0.0f;
    float gainReductionDb = 0.0f;
    float stagePeakDb = 0.0f;

    float attackCoefficient = 0.0f;
    float fastReleaseCoefficient = 0.0f;
    float slowReleaseCoefficient = 0.0f;
    float peakReleaseCoefficient = 0.0f;

    // The bias stage removes its own DC with a one-pole high-pass at ~5 Hz.
    std::array<float, 2> dcBlockX1 {};
    std::array<float, 2> dcBlockY1 {};
    float dcBlockCoefficient = 0.0f;

    std::atomic<float> gainReductionPeakDb { 0.0f };
    std::atomic<float> currentGainReductionDb { 0.0f };

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVariMuCompressorAudioProcessor)
};
