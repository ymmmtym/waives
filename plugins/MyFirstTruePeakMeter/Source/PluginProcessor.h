#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "TruePeakDetector.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* reference = "reference";
    inline constexpr const char* hold      = "hold";
}

class MyFirstTruePeakMeterAudioProcessor final : public juce::AudioProcessor
{
public:
    struct MeterValues
    {
        float samplePeakDb = -100.0f;
        float truePeakDb   = -100.0f;
    };

    MyFirstTruePeakMeterAudioProcessor();
    ~MyFirstTruePeakMeterAudioProcessor() override;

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
    /** Returns the peaks since the previous call and clears them. The audio
        thread only ever merges into the atomics, so the timer that calls this
        never races with it. */
    MeterValues readAndClearPeaks() noexcept;

    bool isHoldingPeaks() const noexcept { return holdParameter->load() > 0.5f; }
    float getReferenceDb() const noexcept { return referenceParameter->load(); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool meter);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* referenceParameter = nullptr;
    std::atomic<float>* holdParameter      = nullptr;

    std::array<waives::truepeak::Detector, 2> detectors;

    std::atomic<float> samplePeak { 0.0f };
    std::atomic<float> truePeak   { 0.0f };

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTruePeakMeterAudioProcessor)
};
