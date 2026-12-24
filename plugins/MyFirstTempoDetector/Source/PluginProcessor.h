#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "TempoDetector.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* minBpm = "minBpm";
    inline constexpr const char* maxBpm = "maxBpm";
    inline constexpr const char* sensitivity = "sensitivity";
}

class MyFirstTempoDetectorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstTempoDetectorAudioProcessor();
    ~MyFirstTempoDetectorAudioProcessor() override;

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
    float getDetectedBpm() const noexcept { return detector.getBpm(); }
    float getConfidence() const noexcept { return detector.getConfidence(); }

    /** Forgets the current estimate and starts listening again. */
    void requestReset() noexcept { resetRequested.store (true, std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void analyse (juce::AudioBuffer<float>& buffer);

    juce::AudioProcessorValueTreeState apvts;

    waives::dsp::TempoDetector detector;

    std::atomic<float>* minBpmParameter = nullptr;
    std::atomic<float>* maxBpmParameter = nullptr;
    std::atomic<float>* sensitivityParameter = nullptr;

    std::atomic<bool> resetRequested { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTempoDetectorAudioProcessor)
};
