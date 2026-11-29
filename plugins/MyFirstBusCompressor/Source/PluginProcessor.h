#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* ratio     = "ratio";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* knee      = "knee";
    inline constexpr const char* sidechain = "sidechain";
    inline constexpr const char* makeup    = "makeup";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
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

    using juce::AudioProcessor::processBlock;   // keep the double-precision overload visible
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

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

    /** Largest gain reduction of the last block, in dB (0 means no reduction).
        The editor reads this and applies its own decay. */
    float getGainReductionDb() const noexcept { return gainReductionDb.load (std::memory_order_relaxed); }

    /** Applies one of the factory presets (see getProgramName()). */
    void applyFactoryPreset (int index);

    //==========================================================================
    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /** Gain change in dB for one detector level, soft knee included. Always
        zero or negative: the compressor never adds gain. */
    static float gainReductionFor (float levelDb, float thresholdDb, float ratio,
                                   float kneeDb) noexcept;

    static float smoothingCoefficient (float timeMs, double sampleRate) noexcept;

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

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMakeupDb;

    // Detector high-pass. One filter for the stereo sum, because both channels
    // must be reduced by the same amount or the image shifts.
    waives::dsp::Biquad sidechainFilter;
    float sidechainHz = 0.0f;

    float attackCoefficient  = 0.0f;
    float releaseCoefficient = 0.0f;

    // Gain reduction in dB, smoothed per sample: attack when it grows, release
    // when it shrinks.
    float currentGainReductionDb = 0.0f;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  gainReductionDb { 0.0f };
    std::atomic<int>    currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstBusCompressorAudioProcessor)
};
