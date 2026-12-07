#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate   = "rate";
    inline constexpr const char* steps  = "steps";
    inline constexpr const char* depth  = "depth";
    inline constexpr const char* shape  = "shape";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";

    inline constexpr int maxSteps = 16;

    /** "step01" .. "step16"; the index is one based to match the panel. */
    inline juce::String stepId (int oneBasedIndex)
    {
        return "step" + juce::String (oneBasedIndex).paddedLeft ('0', 2);
    }
}

class MyFirstTranceGateAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstTranceGateAudioProcessor();
    ~MyFirstTranceGateAudioProcessor() override;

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
    /** Envelope value of the last processed sample (1 = open, 0 = closed). */
    float getCurrentGain() const noexcept { return currentGain.load (std::memory_order_relaxed); }
    int   getCurrentStep() const noexcept { return currentStep.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter   = nullptr;
    std::atomic<float>* stepsParameter  = nullptr;
    std::atomic<float>* depthParameter  = nullptr;
    std::atomic<float>* shapeParameter  = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    std::array<std::atomic<float>*, ParamIDs::maxSteps> stepParameters {};

    // Mix is smoothed so a bypass change crossfades instead of stepping.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Envelope state: the gate is a one-pole towards the current step's target,
    // so opening and closing are both short glides rather than hard edits.
    float gateGain = 1.0f;

    int    stepIndex = 0;
    double stepProgress = 0.0;   // 0..1 through the current step
    double lastBpm = 120.0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentGain       { 1.0f };
    std::atomic<int>    currentStep       { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTranceGateAudioProcessor)
};
