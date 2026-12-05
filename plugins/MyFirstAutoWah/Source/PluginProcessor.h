#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* frequency   = "frequency";
    inline constexpr const char* range       = "range";
    inline constexpr const char* resonance   = "resonance";
    inline constexpr const char* sensitivity = "sensitivity";
    inline constexpr const char* attack      = "attack";
    inline constexpr const char* release     = "release";
    inline constexpr const char* mix         = "mix";
    inline constexpr const char* output      = "output";
    inline constexpr const char* bypass      = "bypass";
}

class MyFirstAutoWahAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoWahAudioProcessor();
    ~MyFirstAutoWahAudioProcessor() override;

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
    /** Filter corner of the last processed sample, for the editor readout. */
    float getCurrentCutoffHz() const noexcept { return currentCutoff.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void retuneFilters (double sampleRate, float cutoff, float q);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* frequencyParameter   = nullptr;
    std::atomic<float>* rangeParameter       = nullptr;
    std::atomic<float>* resonanceParameter   = nullptr;
    std::atomic<float>* sensitivityParameter = nullptr;
    std::atomic<float>* attackParameter      = nullptr;
    std::atomic<float>* releaseParameter     = nullptr;
    std::atomic<float>* mixParameter         = nullptr;
    std::atomic<float>* outputParameter      = nullptr;
    std::atomic<float>* bypassParameter      = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutput;

    // One resonant band-pass per channel. Coefficients are updated from the
    // audio thread by value, so no allocation happens there.
    std::array<waives::dsp::Biquad, 2> filters;
    float lastCutoff = -1.0f;
    float lastQ = -1.0f;
    float envelope = 0.0f;

    std::atomic<float> currentCutoff { 0.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoWahAudioProcessor)
};
