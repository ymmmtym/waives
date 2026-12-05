#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* mains     = "mains";
    inline constexpr const char* harmonics = "harmonics";
    inline constexpr const char* q         = "q";
    inline constexpr const char* depth     = "depth";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstDeHummerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDeHummerAudioProcessor();
    ~MyFirstDeHummerAudioProcessor() override;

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
    /** Peak attenuation since the last call, in positive decibels. Reading it
        clears it, so the editor's timer owns the meter ballistics. */
    float getHumReductionDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static constexpr int maxHarmonics = 8;
    static constexpr int maxChannels  = 2;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* mainsParameter     = nullptr;
    std::atomic<float>* harmonicsParameter = nullptr;
    std::atomic<float>* qParameter         = nullptr;
    std::atomic<float>* depthParameter     = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    // Depth is smoothed so dragging the knob (and the bypass crossfade) never
    // steps a gain.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Fixed-size cascade: nothing here allocates, so processBlock() is safe.
    std::array<std::array<waives::dsp::Biquad, maxHarmonics>, maxChannels> notches;
    std::array<waives::dsp::Coefficients, maxHarmonics> notchCoefficients {};
    std::array<bool, maxHarmonics> notchActive {};

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> humReductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDeHummerAudioProcessor)
};
