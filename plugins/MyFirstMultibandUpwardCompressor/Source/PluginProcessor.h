#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

#include "WaivesDsp.h"

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* threshold     = "threshold";
    inline constexpr const char* ratio         = "ratio";
    inline constexpr const char* attack        = "attack";
    inline constexpr const char* release       = "release";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandUpwardCompressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandUpwardCompressorAudioProcessor();
    ~MyFirstMultibandUpwardCompressorAudioProcessor() override;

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

    /** Boost currently applied to band 0 (low), 1 (mid) or 2 (high), in dB. */
    float getCurrentBoostDb (int band) const noexcept;

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateCrossoverCoefficients (double sampleRate) noexcept;

    // Two cascaded 2nd-order Butterworth sections are a 4th-order
    // Linkwitz-Riley band edge.
    struct LinkwitzRiley4
    {
        void reset() noexcept { first.reset(); second.reset(); }
        float process (float x) noexcept { return second.processSample (first.processSample (x)); }

        waives::dsp::Biquad first, second;
    };

    // A series split: the mid band is the high side of the low crossover,
    // lowpassed at the high crossover. Subtracting the edges from the input
    // instead leaves the bass in the mid band, because an IIR lowpass passes
    // 100 Hz at ~0 dB with a large phase shift, so `input - low` is not small.
    // The bands then sum to an allpass rather than an exact copy of the input.
    struct BandSplit
    {
        void reset() noexcept { lowPass.reset(); highSide.reset(); midPass.reset(); highPass.reset(); }

        void process (float input, float& low, float& mid, float& high) noexcept
        {
            low = lowPass.process (input);

            const auto rest = highSide.process (input);
            mid  = midPass.process (rest);
            high = highPass.process (rest);
        }

        LinkwitzRiley4 lowPass, highSide, midPass, highPass;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* thresholdParameter     = nullptr;
    std::atomic<float>* ratioParameter         = nullptr;
    std::atomic<float>* attackParameter        = nullptr;
    std::atomic<float>* releaseParameter       = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // [channel]
    static constexpr int maxChannels = 2;

    std::array<BandSplit, maxChannels> splits;

    // One detector per band, linked across channels, so the stereo image stays
    // put: a loud left channel must not lift the right one differently.
    // Cached so the eight coefficient sets are only rebuilt when a crossover
    // actually moves rather than on every block.
    double lastCrossoverSampleRate = -1.0;
    float  lastLowCrossoverHz      = -1.0f;
    float  lastHighCrossoverHz     = -1.0f;

    std::array<float, 3> envelopes {};
    std::array<float, 3> gainsDb {};

    std::atomic<float> lowBoostDb  { 0.0f };
    std::atomic<float> midBoostDb  { 0.0f };
    std::atomic<float> highBoostDb { 0.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandUpwardCompressorAudioProcessor)
};
