#pragma once

#include "WaivesDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowAttack     = "lowAttack";
    inline constexpr const char* lowSustain    = "lowSustain";
    inline constexpr const char* midAttack     = "midAttack";
    inline constexpr const char* midSustain    = "midSustain";
    inline constexpr const char* highAttack    = "highAttack";
    inline constexpr const char* highSustain   = "highSustain";
    inline constexpr const char* lowFrequency  = "lowFrequency";
    inline constexpr const char* highFrequency = "highFrequency";
    inline constexpr const char* speed         = "speed";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandTransientShaperAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandTransientShaperAudioProcessor();
    ~MyFirstMultibandTransientShaperAudioProcessor() override;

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
    static constexpr int numBands = 3;
    static constexpr int maxChannels = 2;

    // Two cascaded 2nd-order sections per branch give a 4th-order (24 dB/oct)
    // Linkwitz-Riley slope; the low and high branches of one split sum to a
    // flat-magnitude allpass.
    struct BiquadPair
    {
        waives::dsp::Biquad first;
        waives::dsp::Biquad second;

        void reset() noexcept
        {
            first.reset();
            second.reset();
        }

        void setCoefficients (const waives::dsp::Coefficients& c) noexcept
        {
            first.setCoefficients (c);
            second.setCoefficients (c);
        }

        float processSample (float x) noexcept
        {
            return second.processSample (first.processSample (x));
        }
    };

    // Per channel: the lower split runs on the input, the upper split on the
    // high branch of the lower one. Each split owns both of its branches.
    struct ChannelSplitter
    {
        BiquadPair low;
        BiquadPair upperLow;
        BiquadPair upperHigh;
        BiquadPair high;

        void reset() noexcept
        {
            low.reset();
            high.reset();
            upperLow.reset();
            upperHigh.reset();
        }

        void split (float input, float* lowMidHigh) noexcept
        {
            const auto lowBand = low.processSample (input);
            const auto rest    = high.processSample (input);

            lowMidHigh[0] = lowBand;
            lowMidHigh[1] = upperLow.processSample (rest);
            lowMidHigh[2] = upperHigh.processSample (rest);
        }
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retuneCrossover (double sampleRate, float low, float high, int numChannels) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowAttackParameter    = nullptr;
    std::atomic<float>* lowSustainParameter   = nullptr;
    std::atomic<float>* midAttackParameter    = nullptr;
    std::atomic<float>* midSustainParameter   = nullptr;
    std::atomic<float>* highAttackParameter   = nullptr;
    std::atomic<float>* highSustainParameter  = nullptr;
    std::atomic<float>* lowFrequencyParameter  = nullptr;
    std::atomic<float>* highFrequencyParameter = nullptr;
    std::atomic<float>* speedParameter   = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* mixParameter     = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };

    juce::SmoothedValue<float> smoothedLowFrequency;
    juce::SmoothedValue<float> smoothedHighFrequency;
    std::array<juce::SmoothedValue<float>, numBands> smoothedShaping;
    juce::SmoothedValue<float> smoothedOutputGain;
    juce::SmoothedValue<float> smoothedWet;

    std::array<ChannelSplitter, maxChannels> splitters;

    std::array<float, numBands> fastEnvelope {};
    std::array<float, numBands> slowEnvelope {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandTransientShaperAudioProcessor)
};
