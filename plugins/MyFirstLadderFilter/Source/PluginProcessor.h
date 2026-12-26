#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <cmath>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* cutoff    = "cutoff";
    inline constexpr const char* resonance = "resonance";
    inline constexpr const char* drive     = "drive";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

// Four cascaded one-pole TPT lowpasses with a global feedback path: the
// classic transistor-ladder topology. The feedback is taken from the previous
// sample so the nonlinearity cannot create an algebraic loop; tanh() keeps the
// resonance bounded at the top of its range instead of blowing up.
struct LadderLowpass
{
    void reset() noexcept
    {
        stages.fill (0.0f);
        previous = 0.0f;
    }

    void setCutoff (float hertz, double sampleRate) noexcept
    {
        if (sampleRate <= 0.0)
            return;

        const auto clamped = (double) juce::jlimit (20.0f, (float) (sampleRate * 0.45), hertz);
        const auto g = (float) std::tan (juce::MathConstants<double>::pi * clamped / sampleRate);
        onePoleGain = g / (1.0f + g);
    }

    float processSample (float input, float feedback) noexcept
    {
        auto value = input - feedback * std::tanh (previous);

        for (auto& stage : stages)
        {
            const auto v = (value - stage) * onePoleGain;
            value = v + stage;
            stage = value + v;
        }

        previous = value;

        // The feedback drops the passband by 1/(1 + k); this restores it so the
        // resonance control changes the peak, not the overall level.
        return value * (1.0f + feedback);
    }

    std::array<float, 4> stages {};
    float onePoleGain = 0.0f;
    float previous = 0.0f;
};

class MyFirstLadderFilterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstLadderFilterAudioProcessor();
    ~MyFirstLadderFilterAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* cutoffParameter    = nullptr;
    std::atomic<float>* resonanceParameter = nullptr;
    std::atomic<float>* driveParameter     = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedCutoff;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedResonance;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDriveDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::array<LadderLowpass, 2> filters;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLadderFilterAudioProcessor)
};
