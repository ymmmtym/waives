#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "AlignerDsp.h"
#include "WaivesDsp.h"

#include <atomic>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* delay    = "delay";
    inline constexpr const char* channel  = "channel";
    inline constexpr const char* polarity = "polarity";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstStereoAlignerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstStereoAlignerAudioProcessor();
    ~MyFirstStereoAlignerAudioProcessor() override;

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
    float getCorrelation() const noexcept { return correlation.load (std::memory_order_relaxed); }
    int   getFixedLatencySamples() const noexcept { return fixedLatency.load (std::memory_order_relaxed); }
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }

    /** Message-thread only: measures the offset between the captured channels
        and writes it into the delay and channel parameters. Returns false and
        leaves the parameters alone when there is not enough correlated audio. */
    bool performAutoAlign();
    juce::String getLastAlignStatus() const;

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void captureInput (const juce::AudioBuffer<float>& buffer) noexcept;
    void setParameterValue (const char* parameterID, float realValue);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* delayParameter    = nullptr;
    std::atomic<float>* channelParameter  = nullptr;
    std::atomic<float>* polarityParameter = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedExtraDelay;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    waives::dsp::DelayLine delayLine;
    waives::stereoaligner::CorrelationMeter correlationMeter;

    // Lock-free capture of the raw input for the auto-align analysis. The
    // audio thread only writes; draining happens on the message thread.
    static constexpr int captureFrames = 16384;
    static constexpr int analysisFrames = 4096;
    static constexpr int minAnalysisFrames = 512;

    juce::AbstractFifo captureFifo { captureFrames };
    std::vector<float> captureLeft;
    std::vector<float> captureRight;

    std::atomic<int>    fixedLatency     { 0 };
    std::atomic<int>    currentChannels  { 2 };
    std::atomic<float>  correlation      { 0.0f };
    std::atomic<int>    currentBlockSize { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    juce::String lastAlignStatus { "Ready" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstStereoAlignerAudioProcessor)
};
