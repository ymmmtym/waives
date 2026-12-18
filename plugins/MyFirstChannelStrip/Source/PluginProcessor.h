#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* input      = "input";
    inline constexpr const char* hpfOn      = "hpfOn";
    inline constexpr const char* hpf        = "hpf";
    inline constexpr const char* lowGain    = "lowGain";
    inline constexpr const char* midFreq    = "midFreq";
    inline constexpr const char* midGain    = "midGain";
    inline constexpr const char* midQ       = "midQ";
    inline constexpr const char* highGain   = "highGain";
    inline constexpr const char* threshold  = "threshold";
    inline constexpr const char* ratio      = "ratio";
    inline constexpr const char* attack     = "attack";
    inline constexpr const char* release    = "release";
    inline constexpr const char* knee       = "knee";
    inline constexpr const char* makeup     = "makeup";
    inline constexpr const char* output     = "output";
    inline constexpr const char* bypass     = "bypass";
}

class MyFirstChannelStripAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstChannelStripAudioProcessor();
    ~MyFirstChannelStripAudioProcessor() override;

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

    /** Gain reduction in dB, positive. Reading it clears the peak, so the
        editor shows the loudest reduction since the previous timer tick. */
    float readGainReductionDb() noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCoefficients (bool resetState) noexcept;
    static float computeTargetGainDb (float levelDb, float thresholdDb,
                                      float ratio, float kneeDb) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* inputParameter     = nullptr;
    std::atomic<float>* hpfOnParameter     = nullptr;
    std::atomic<float>* hpfParameter       = nullptr;
    std::atomic<float>* lowGainParameter   = nullptr;
    std::atomic<float>* midFreqParameter   = nullptr;
    std::atomic<float>* midGainParameter   = nullptr;
    std::atomic<float>* midQParameter      = nullptr;
    std::atomic<float>* highGainParameter  = nullptr;
    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* ratioParameter     = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* kneeParameter      = nullptr;
    std::atomic<float>* makeupParameter    = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedInputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowGainDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidGainDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighGainDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMakeupDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Per channel, in signal order.
    std::array<waives::dsp::Biquad, 2> highPassFilters;
    std::array<waives::dsp::Biquad, 2> lowShelfFilters;
    std::array<waives::dsp::Biquad, 2> midFilters;
    std::array<waives::dsp::Biquad, 2> highShelfFilters;

    // The values the live coefficients were built from, so the audio thread
    // retunes only when something actually moved.
    std::array<float, 7> tunedValues {};

    float currentGainReductionDb = 0.0f;
    std::atomic<float> gainReductionPeakDb { 0.0f };

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChannelStripAudioProcessor)
};
