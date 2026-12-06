#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate     = "rate";
    inline constexpr const char* sync     = "sync";
    inline constexpr const char* division = "division";
    inline constexpr const char* shape    = "shape";
    inline constexpr const char* depth    = "depth";
    inline constexpr const char* centre   = "centre";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstAutoPanAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoPanAudioProcessor();
    ~MyFirstAutoPanAudioProcessor() override;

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
    /** The LFO frequency the last block ran at, in Hz. Tempo sync resolves it
        from the host BPM, so the editor can show the result. */
    double getCurrentLfoFrequency() const noexcept
    {
        return currentLfoFrequency.load (std::memory_order_relaxed);
    }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    double resolveLfoFrequency() const;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter     = nullptr;
    std::atomic<float>* syncParameter     = nullptr;
    std::atomic<float>* divisionParameter = nullptr;
    std::atomic<float>* shapeParameter    = nullptr;
    std::atomic<float>* depthParameter    = nullptr;
    std::atomic<float>* centreParameter   = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // Smoothed per sample so a knob move ramps instead of stepping. Depth and
    // mix reach their targets exactly, which keeps depth 0 % an exact
    // pass-through.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDepth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // The LFO free-runs across blocks; a block boundary must not restart it.
    float lfoPhase = 0.0f;

    std::atomic<double> currentLfoFrequency { 0.0 };
    std::atomic<int>    currentBlockSize    { 0 };
    std::atomic<double> currentSampleRate   { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoPanAudioProcessor)
};
