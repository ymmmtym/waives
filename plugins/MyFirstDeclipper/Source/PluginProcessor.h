#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* restore   = "restore";
    inline constexpr const char* output    = "output";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

/** Reconstructs the peaks of hard-clipped material. A clipped run is replaced
    by a cubic Hermite curve that joins the last good sample before the run to
    the first one after it, using the surrounding waveform to estimate the
    slope. The output is delayed by the lookahead so a run's end is known. */
class MyFirstDeclipperAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDeclipperAudioProcessor();
    ~MyFirstDeclipperAudioProcessor() override;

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
    static constexpr int getLookaheadSamples() noexcept { return lookaheadSamples; }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void reconstructChunk (const float* extended, int totalSamples,
                           float* destination, int numOutputs,
                           float thresholdLinear, float restoreAmount) const noexcept;

    // Lookahead is the delay the output carries: a clipped run is only rebuilt
    // once its first unclipped neighbour has arrived.
    static constexpr int lookaheadSamples = 128;
    static constexpr int historyLength    = 2 * lookaheadSamples;
    static constexpr int maxChunkSamples  = 512;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* restoreParameter   = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Per-channel history, chunk scratch and the reconstructed wet samples.
    std::vector<float> history;
    std::vector<float> extended;
    std::vector<float> wetGain;
    std::vector<float> wetMix;
    juce::AudioBuffer<float> wetBuffer;

    int preparedChannels = 0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDeclipperAudioProcessor)
};
