#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* depth     = "depth";
    inline constexpr const char* attack    = "attack";
    inline constexpr const char* release   = "release";
    inline constexpr const char* hold      = "hold";
    inline constexpr const char* bypass    = "bypass";
}

class MyFirstDuckerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDuckerAudioProcessor();
    ~MyFirstDuckerAudioProcessor() override;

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
    /** Peak ducking since the last call, in positive decibels. Reading it
        clears it, so the editor's timer owns the meter ballistics. */
    float getGainReductionDb() const noexcept;

    /** True while the host has the sidechain bus enabled, so the detector is
        driven by it instead of by the main input. */
    bool isUsingSidechain() const noexcept { return usingSidechain.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* depthParameter     = nullptr;
    std::atomic<float>* attackParameter    = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* holdParameter      = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float> smoothedWet;

    // Linear ducking gain. It survives the block boundary, otherwise a release
    // longer than one buffer would restart on every block.
    float envelopeGain = 1.0f;
    int   holdCounter  = 0;

    mutable std::atomic<float> gainReductionPeakDb { 0.0f };
    std::atomic<bool>   usingSidechain { false };
    std::atomic<double> currentSampleRate { 48000.0 };
    std::atomic<int>    currentBlockSize { 512 };
    std::atomic<int>    activeChannels { 2 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDuckerAudioProcessor)
};
