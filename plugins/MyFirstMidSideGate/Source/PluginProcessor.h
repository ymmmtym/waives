#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* midGate       = "midGate";
    inline constexpr const char* sideGate      = "sideGate";
    inline constexpr const char* midThreshold  = "midThreshold";
    inline constexpr const char* sideThreshold = "sideThreshold";
    inline constexpr const char* hysteresis    = "hysteresis";
    inline constexpr const char* attack        = "attack";
    inline constexpr const char* hold          = "hold";
    inline constexpr const char* release       = "release";
    inline constexpr const char* rangeDb       = "range";
    inline constexpr const char* detectHpf     = "detectHpf";
    inline constexpr const char* monitor       = "monitor";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMidSideGateAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMidSideGateAudioProcessor();
    ~MyFirstMidSideGateAudioProcessor() override;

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
    /** Deepest attenuation since the last call, in positive decibels. Reading
        it clears it, so the editor's timer owns the meter ballistics. */
    float getAttenuationDb() const noexcept;

    bool isMidGateOpen()  const noexcept { return midOpen.load (std::memory_order_relaxed); }
    bool isSideGateOpen() const noexcept { return sideOpen.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    enum MonitorMode { stereo = 0, midOnly = 1, sideOnly = 2 };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retuneDetector (double sampleRate, double frequency);

    // One gate's state: detector envelope, open flag and gain ramp.
    struct Gate
    {
        float envelope = 0.0f;
        float gain = 1.0f;
        bool  open = false;
        int   holdSamplesLeft = 0;

        void reset (float floorGain) noexcept
        {
            envelope = 0.0f;
            gain = floorGain;
            open = false;
            holdSamplesLeft = 0;
        }
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* midGateParameter       = nullptr;
    std::atomic<float>* sideGateParameter      = nullptr;
    std::atomic<float>* midThresholdParameter  = nullptr;
    std::atomic<float>* sideThresholdParameter = nullptr;
    std::atomic<float>* hysteresisParameter    = nullptr;
    std::atomic<float>* attackParameter        = nullptr;
    std::atomic<float>* holdParameter          = nullptr;
    std::atomic<float>* releaseParameter       = nullptr;
    std::atomic<float>* rangeParameter         = nullptr;
    std::atomic<float>* detectHpfParameter     = nullptr;
    std::atomic<float>* monitorParameter       = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Detector high-pass state, mid and side separately. Only retuning writes
    // to it, so the audio thread never allocates.
    std::array<waives::dsp::Biquad, 2> detectorFilters;
    float detectorFrequency = -1.0f;

    Gate midGateState, sideGateState;

    std::atomic<bool> midOpen  { false };
    std::atomic<bool> sideOpen { false };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> attenuationPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideGateAudioProcessor)
};
