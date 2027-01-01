#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* cutoff      = "cutoff";
    inline constexpr const char* depth       = "depth";
    inline constexpr const char* attack      = "attack";
    inline constexpr const char* decay       = "decay";
    inline constexpr const char* sensitivity = "sensitivity";
    inline constexpr const char* resonance   = "resonance";
    inline constexpr const char* mode        = "mode";
    inline constexpr const char* mix         = "mix";
    inline constexpr const char* output      = "output";
    inline constexpr const char* bypass      = "bypass";
}

/** A vactrol low-pass gate.

    One opto-electric envelope drives both a two-pole low-pass corner and a VCA,
    the way a Buchla 292 style gate couples them: the same control voltage
    opens the filter and lifts the level, which is what gives the plucked
    character instead of a plain gate or a plain envelope filter.

    The opto response is an asymmetric lag (fast rise, slow fall) whose value is
    remembered, so the tail of one hit bleeds into the next one. */
class MyFirstLowPassGateAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstLowPassGateAudioProcessor();
    ~MyFirstLowPassGateAudioProcessor() override;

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

    /** The opto control voltage, 0..1. The editor draws it as a meter. */
    float getEnvelope() const noexcept { return envelopeMeter.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    /** Topology-preserving state variable low-pass. It stays stable while the
        corner is swept from the audio thread, which a biquad that recomputes
        its coefficients mid-sweep does not. */
    struct LowPass
    {
        void setCutoff (float hertz, float q, float sampleRate) noexcept;
        void reset() noexcept;
        float processSample (float x, float drive) noexcept;

        float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
        float ic1 = 0.0f, ic2 = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* cutoffParameter      = nullptr;
    std::atomic<float>* depthParameter       = nullptr;
    std::atomic<float>* attackParameter      = nullptr;
    std::atomic<float>* decayParameter       = nullptr;
    std::atomic<float>* sensitivityParameter = nullptr;
    std::atomic<float>* resonanceParameter   = nullptr;
    std::atomic<float>* modeParameter        = nullptr;
    std::atomic<float>* mixParameter         = nullptr;
    std::atomic<float>* outputParameter      = nullptr;
    std::atomic<float>* bypassParameter      = nullptr;

    std::array<LowPass, 2> filters;

    juce::SmoothedValue<float> smoothedWet;
    juce::SmoothedValue<float> smoothedOutputGain;

    float envelope = 0.0f;

    // Filter coefficients are refreshed every control tick; the opto voltage
    // itself is updated per sample.
    int controlCounter = 0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<float>  envelopeMeter     { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLowPassGateAudioProcessor)
};
