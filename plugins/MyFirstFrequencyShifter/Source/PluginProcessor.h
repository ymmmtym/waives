#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* shift  = "shift";
    inline constexpr const char* offset = "offset";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* output = "output";
    inline constexpr const char* bypass = "bypass";
}

// Moves the whole spectrum by a fixed number of hertz: a Hilbert transformer
// builds the quadrature signal, then a complex rotation against the shift
// frequency produces a single sideband (Bode-style frequency shifting).
class MyFirstFrequencyShifterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstFrequencyShifterAudioProcessor();
    ~MyFirstFrequencyShifterAudioProcessor() override;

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
    /** Latency of the Hilbert transformer, in samples. */
    static constexpr int latencySamples = 64;
    static constexpr int hilbertTaps    = latencySamples * 2 + 1;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    /** Shift applied to the left channel, in hertz, as the audio thread last saw it. */
    float getCurrentShiftHz() const noexcept { return currentShiftHz.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* shiftParameter  = nullptr;
    std::atomic<float>* offsetParameter = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;

    // Windowed Hilbert kernel, built once per prepareToPlay().
    std::vector<float> hilbertKernel;

    // One circular history per channel, holding the (DC-blocked) input the
    // kernel and the in-phase tap read from.
    std::vector<float> history;
    int historyIndex = 0;

    // The dry signal has to wait for the transformer, otherwise the bypass
    // crossfade mixes two different moments in time.
    waives::dsp::DelayLine dryDelay;

    std::array<waives::dsp::Biquad, 2> dcBlocker;

    // Shift oscillator kept as a rotating unit vector, so the audio thread never
    // calls sin/cos per sample.
    std::array<float, 2> phaseCos { 1.0f, 1.0f };
    std::array<float, 2> phaseSin { 0.0f, 0.0f };
    int renormCountdown = 0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentShiftHz    { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstFrequencyShifterAudioProcessor)
};
