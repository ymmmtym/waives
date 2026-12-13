#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "ScopeBuffer.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* timeMs       = "timeMs";
    inline constexpr const char* triggerLevel = "triggerLevel";
    inline constexpr const char* triggerEdge  = "triggerEdge";
    inline constexpr const char* autoTrigger  = "autoTrigger";
    inline constexpr const char* displayGain  = "displayGain";
    inline constexpr const char* channel      = "channel";
    inline constexpr const char* freeze       = "freeze";
    inline constexpr const char* bypass       = "bypass";
}

class MyFirstOscilloscopeAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstOscilloscopeAudioProcessor();
    ~MyFirstOscilloscopeAudioProcessor() override;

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

    /** Number of samples the editor should display for the current time knob. */
    int getWindowSamples() const noexcept;

    /** Message thread. Fills `destination` with the current window and writes
        its length to `numSamples`. Returns false until enough audio arrived. */
    bool pullWaveform (float* destination, int& numSamples);

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* timeMsParameter       = nullptr;
    std::atomic<float>* triggerLevelParameter = nullptr;
    std::atomic<float>* triggerEdgeParameter  = nullptr;
    std::atomic<float>* autoTriggerParameter  = nullptr;
    std::atomic<float>* displayGainParameter  = nullptr;
    std::atomic<float>* channelParameter      = nullptr;
    std::atomic<float>* freezeParameter       = nullptr;
    std::atomic<float>* bypassParameter       = nullptr;

    waives::scope::ScopeBuffer scope;

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstOscilloscopeAudioProcessor)
};
