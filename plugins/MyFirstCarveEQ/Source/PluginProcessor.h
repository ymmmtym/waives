#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr int numBands = 4;

    inline constexpr const char* bandFrequency[numBands] = { "lowFreq", "lowMidFreq", "highMidFreq", "highFreq" };
    inline constexpr const char* bandDepth[numBands]     = { "lowDepth", "lowMidDepth", "highMidDepth", "highDepth" };

    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstCarveEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstCarveEQAudioProcessor();
    ~MyFirstCarveEQAudioProcessor() override;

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
    /** Deepest carve since the last call, in positive decibels. Reading it
        clears it, so the editor's timer owns the meter ballistics. */
    float getBandReductionDb (int band) const noexcept;

    /** True while the host has the sidechain bus enabled, so the detector is
        driven by it instead of by the main input. */
    bool isUsingSidechain() const noexcept { return usingSidechain.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    struct Band
    {
        // Frequency is smoothed so a knob move never re-tunes the filters in one
        // jump; the coefficients are only refreshed every `coefficientBlock`
        // samples, which is what the smoothing is sampled at.
        juce::SmoothedValue<float> frequency;

        std::array<waives::dsp::Biquad, 2> detector;   // band-pass on the key signal
        std::array<waives::dsp::Biquad, 2> bell;       // peaking cut on the main signal

        float reductionDb = 0.0f;   // current carve depth, positive decibels
        bool  engaged = false;      // true while `bell` holds real coefficients
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateBandCoefficients (Band& band, float frequencyHz, double sampleRate);

    juce::AudioProcessorValueTreeState apvts;

    std::array<std::atomic<float>*, ParamIDs::numBands> bandFrequencyParameters {};
    std::array<std::atomic<float>*, ParamIDs::numBands> bandDepthParameters {};
    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    std::array<Band, ParamIDs::numBands> bands;

    juce::SmoothedValue<float> smoothedWet;
    juce::SmoothedValue<float> smoothedMix;
    juce::SmoothedValue<float> smoothedOutput;

    mutable std::array<std::atomic<float>, ParamIDs::numBands> reductionPeakDb {};

    std::atomic<bool>   usingSidechain { false };
    std::atomic<double> currentSampleRate { 48000.0 };
    std::atomic<int>    currentBlockSize { 512 };
    std::atomic<int>    activeChannels { 2 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCarveEQAudioProcessor)
};
