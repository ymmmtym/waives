#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "SpectrumAnalyzer.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* tilt      = "tilt";
    inline constexpr const char* smoothing = "smoothing";
    inline constexpr const char* peakHold  = "peakHold";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstSpectrumAnalyzerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpectrumAnalyzerAudioProcessor();
    ~MyFirstSpectrumAnalyzerAudioProcessor() override;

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

    /** Message thread. Returns false until a full FFT frame has arrived. */
    bool pullSpectrum (std::array<float, waives::spectrum::numBins>& binsDb);

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* tiltParameter      = nullptr;
    std::atomic<float>* smoothingParameter = nullptr;
    std::atomic<float>* peakHoldParameter  = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    waives::spectrum::Analyzer analyzer;
    std::array<float, waives::spectrum::numBins> smoothedBins {};
    std::array<float, waives::spectrum::numBins> heldPeaks {};

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectrumAnalyzerAudioProcessor)
};
