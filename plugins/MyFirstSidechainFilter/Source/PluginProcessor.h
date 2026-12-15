#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* highPass  = "highPass";
    inline constexpr const char* highPassQ = "highPassQ";
    inline constexpr const char* lowPass   = "lowPass";
    inline constexpr const char* lowPassQ  = "lowPassQ";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstSidechainFilterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSidechainFilterAudioProcessor();
    ~MyFirstSidechainFilterAudioProcessor() override;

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

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void applyCoefficients (double highPassHz, double highPassQ,
                            double lowPassHz, double lowPassQ) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* highPassParameter  = nullptr;
    std::atomic<float>* highPassQParameter = nullptr;
    std::atomic<float>* lowPassParameter   = nullptr;
    std::atomic<float>* lowPassQParameter  = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighPass;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighPassQ;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowPass;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowPassQ;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // A key path is filtered twice: the high pass removes rumble and the low
    // pass removes cymbal bleed, so a compressor reacts to the part it should.
    std::array<waives::dsp::Biquad, 2> highPassFilters;
    std::array<waives::dsp::Biquad, 2> lowPassFilters;

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSidechainFilterAudioProcessor)
};
