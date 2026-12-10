#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "ExpanderDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* ratio     = "ratio";
    inline constexpr const char* range     = "range";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* knee      = "knee";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstExpanderAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstExpanderAudioProcessor();
    ~MyFirstExpanderAudioProcessor() override;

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
    /** Peak gain reduction since the last call, in dB. The editor's meter
        decays it; reading it resets the hold. */
    float readGainReductionDb() noexcept
    {
        return gainReductionDb.exchange (0.0f, std::memory_order_relaxed);
    }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* ratioParameter     = nullptr;
    std::atomic<float>* rangeParameter     = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* kneeParameter      = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    waives::expander::Expander expander;
    std::atomic<float> gainReductionDb { 0.0f };

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstExpanderAudioProcessor)
};
