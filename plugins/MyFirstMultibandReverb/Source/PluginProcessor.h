#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowSend        = "lowSend";
    inline constexpr const char* midSend        = "midSend";
    inline constexpr const char* highSend       = "highSend";
    inline constexpr const char* lowCrossover   = "lowCrossover";
    inline constexpr const char* highCrossover  = "highCrossover";
    inline constexpr const char* size           = "size";
    inline constexpr const char* damping        = "damping";
    inline constexpr const char* width          = "width";
    inline constexpr const char* mix            = "mix";
    inline constexpr const char* output         = "output";
    inline constexpr const char* bypass         = "bypass";
}

/** Reverb with three independent band sends. The input is split into low, mid
    and high bands by a pair of crossovers, each band feeds its own reverb, and
    the three wet signals are summed before the dry/wet mix. */
class MyFirstMultibandReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMultibandReverbAudioProcessor();
    ~MyFirstMultibandReverbAudioProcessor() override;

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
    void updateCrossovers (double sampleRate);
    void updateReverbParameters();

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowSendParameter       = nullptr;
    std::atomic<float>* midSendParameter       = nullptr;
    std::atomic<float>* highSendParameter      = nullptr;
    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* sizeParameter          = nullptr;
    std::atomic<float>* dampingParameter       = nullptr;
    std::atomic<float>* widthParameter         = nullptr;
    std::atomic<float>* mixParameter           = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };

    std::array<waives::dsp::Biquad, 2> lowFilters;
    std::array<waives::dsp::Biquad, 2> midHighPassFilters;
    std::array<waives::dsp::Biquad, 2> midLowPassFilters;
    std::array<waives::dsp::Biquad, 2> highFilters;

    std::array<juce::Reverb, 3> reverbs;
    std::array<juce::AudioBuffer<float>, 3> bandBuffers;
    juce::AudioBuffer<float> wetBuffer;

    juce::SmoothedValue<float> smoothedLowSend;
    juce::SmoothedValue<float> smoothedMidSend;
    juce::SmoothedValue<float> smoothedHighSend;
    juce::SmoothedValue<float> smoothedLowCrossover;
    juce::SmoothedValue<float> smoothedHighCrossover;
    juce::SmoothedValue<float> smoothedMix;
    juce::SmoothedValue<float> smoothedOutputGain;

    int chunkSize = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMultibandReverbAudioProcessor)
};
