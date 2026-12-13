#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "SuppressorDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* sensitivity = "sensitivity";
    inline constexpr const char* depth       = "depth";
    inline constexpr const char* width       = "width";
    inline constexpr const char* hold        = "hold";
    inline constexpr const char* notches     = "notches";
    inline constexpr const char* bypass      = "bypass";
}

class MyFirstFeedbackSuppressorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstFeedbackSuppressorAudioProcessor();
    ~MyFirstFeedbackSuppressorAudioProcessor() override;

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

    int   getActiveNotchCount() const noexcept { return suppressor.getActiveNotchCount(); }
    float getDetectedFrequency() const noexcept { return suppressor.getDetectedFrequency(); }
    float getNotchFrequency (int index) const noexcept { return suppressor.getNotchFrequency (index); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* sensitivityParameter = nullptr;
    std::atomic<float>* depthParameter       = nullptr;
    std::atomic<float>* widthParameter       = nullptr;
    std::atomic<float>* holdParameter        = nullptr;
    std::atomic<float>* notchesParameter     = nullptr;
    std::atomic<float>* bypassParameter      = nullptr;

    waives::feedback::Suppressor suppressor;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstFeedbackSuppressorAudioProcessor)
};
