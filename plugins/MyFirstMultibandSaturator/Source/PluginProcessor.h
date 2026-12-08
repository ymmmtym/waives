#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

#include "WaivesDsp.h"

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowDrive      = "lowDrive";
    inline constexpr const char* midDrive      = "midDrive";
    inline constexpr const char* highDrive     = "highDrive";
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* output        = "output";
    inline constexpr const char* mix           = "mix";
    inline constexpr const char* bypass        = "bypass";
}

class MyFirstMultibandSaturatorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandSaturatorAudioProcessor();
    ~MyFirstMultibandSaturatorAudioProcessor() override;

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
    void updateFilterCoefficients() noexcept;

    // A fourth-order Linkwitz-Riley split is two identical Butterworth biquads
    // in series, so one coefficient set per crossover is enough.
    struct Crossover
    {
        void setCoefficients (const waives::dsp::Coefficients& coefficients) noexcept
        {
            for (auto& channel : stages)
                for (auto& stage : channel)
                    stage.setCoefficients (coefficients);
        }

        void reset() noexcept
        {
            for (auto& channel : stages)
                for (auto& stage : channel)
                    stage.reset();
        }

        float process (int channel, float input) noexcept
        {
            auto& channelStages = stages[(size_t) juce::jlimit (0, 1, channel)];

            return channelStages[1].processSample (channelStages[0].processSample (input));
        }

        std::array<std::array<waives::dsp::Biquad, 2>, 2> stages;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowDriveParameter      = nullptr;
    std::atomic<float>* midDriveParameter      = nullptr;
    std::atomic<float>* highDriveParameter     = nullptr;
    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowCrossover;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighCrossover;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    Crossover lowCrossoverFilters;
    Crossover midCrossoverFilters;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandSaturatorAudioProcessor)
};
