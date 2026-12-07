#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* midLowGain   = "midLowGain";
    inline constexpr const char* midLowFreq   = "midLowFreq";
    inline constexpr const char* midHighGain  = "midHighGain";
    inline constexpr const char* midHighFreq  = "midHighFreq";
    inline constexpr const char* sideLowGain  = "sideLowGain";
    inline constexpr const char* sideLowFreq  = "sideLowFreq";
    inline constexpr const char* sideHighGain = "sideHighGain";
    inline constexpr const char* sideHighFreq = "sideHighFreq";
    inline constexpr const char* output       = "output";
    inline constexpr const char* bypass       = "bypass";
}

class MyFirstMidSideEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMidSideEQAudioProcessor();
    ~MyFirstMidSideEQAudioProcessor() override;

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

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void applyCoefficients (float midLowDb, float midHighDb, float sideLowDb, float sideHighDb,
                            double midLowHz, double midHighHz, double sideLowHz, double sideHighHz,
                            bool resetState) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* midLowGainParameter   = nullptr;
    std::atomic<float>* midLowFreqParameter   = nullptr;
    std::atomic<float>* midHighGainParameter  = nullptr;
    std::atomic<float>* midHighFreqParameter  = nullptr;
    std::atomic<float>* sideLowGainParameter  = nullptr;
    std::atomic<float>* sideLowFreqParameter  = nullptr;
    std::atomic<float>* sideHighGainParameter = nullptr;
    std::atomic<float>* sideHighFreqParameter = nullptr;
    std::atomic<float>* outputParameter       = nullptr;
    std::atomic<float>* bypassParameter       = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidLowGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidHighGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideLowGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideHighGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One filter chain for the mid signal and one for the side signal: the
    // encode collapses both channels before filtering, so no per-channel state
    // is needed.
    waives::dsp::Biquad midLowShelf, midHighShelf;
    waives::dsp::Biquad sideLowShelf, sideHighShelf;

    double currentMidLowHz   = -1.0;
    double currentMidHighHz  = -1.0;
    double currentSideLowHz  = -1.0;
    double currentSideHighHz = -1.0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideEQAudioProcessor)
};
