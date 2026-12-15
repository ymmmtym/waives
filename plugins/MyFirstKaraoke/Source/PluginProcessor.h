#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "KaraokeDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* mode    = "mode";
    inline constexpr const char* center  = "center";
    inline constexpr const char* lowCut  = "lowCut";
    inline constexpr const char* highCut = "highCut";
    inline constexpr const char* width   = "width";
    inline constexpr const char* output  = "output";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstKaraokeAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstKaraokeAudioProcessor();
    ~MyFirstKaraokeAudioProcessor() override;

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

    std::atomic<float>* modeParameter    = nullptr;
    std::atomic<float>* centerParameter  = nullptr;
    std::atomic<float>* lowCutParameter  = nullptr;
    std::atomic<float>* highCutParameter = nullptr;
    std::atomic<float>* widthParameter   = nullptr;
    std::atomic<float>* outputParameter  = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedCenter;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowCut;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighCut;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedIsolate;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    waives::karaoke::CentreBand centreBand;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstKaraokeAudioProcessor)
};
