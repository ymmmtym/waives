#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "ChannelMatrixDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* ll = "ll";
    inline constexpr const char* lr = "lr";
    inline constexpr const char* rl = "rl";
    inline constexpr const char* rr = "rr";

    inline constexpr const char* invertLeft  = "invertLeft";
    inline constexpr const char* invertRight = "invertRight";

    inline constexpr const char* output = "output";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstChannelMatrixAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstChannelMatrixAudioProcessor();
    ~MyFirstChannelMatrixAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;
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

    std::atomic<float>* llParameter = nullptr;
    std::atomic<float>* lrParameter = nullptr;
    std::atomic<float>* rlParameter = nullptr;
    std::atomic<float>* rrParameter = nullptr;

    std::atomic<float>* invertLeftParameter  = nullptr;
    std::atomic<float>* invertRightParameter = nullptr;

    std::atomic<float>* outputParameter = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLL;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLR;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRL;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRR;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstChannelMatrixAudioProcessor)
};
