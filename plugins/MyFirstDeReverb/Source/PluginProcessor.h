#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* amount      = "amount";
    inline constexpr const char* sensitivity = "sensitivity";
    inline constexpr const char* tail        = "tail";
    inline constexpr const char* mix         = "mix";
    inline constexpr const char* output      = "output";
    inline constexpr const char* bypass      = "bypass";
}

/** De-reverb: pulls the reverberant tail out of a close-miked take.

    Direct sound holds a steady level, while a reverb tail keeps decaying after
    the source has stopped. Comparing a fast and a slow envelope therefore tells
    the two apart: on steady sound both agree, on a decaying tail the slow one
    sits above the fast one. The ratio drives a continuous gain, so this is not
    a gate — there is no threshold and no hold time, and sustained notes pass
    untouched. */
class MyFirstDeReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDeReverbAudioProcessor();
    ~MyFirstDeReverbAudioProcessor() override;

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
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    /** One envelope follower and the smoothed gain it drives, per channel. */
    struct Detector
    {
        float envelope = 0.0f;
        float gain = 1.0f;

        void reset() noexcept { envelope = 0.0f; gain = 1.0f; }
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* amountParameter      = nullptr;
    std::atomic<float>* sensitivityParameter = nullptr;
    std::atomic<float>* tailParameter        = nullptr;
    std::atomic<float>* mixParameter         = nullptr;
    std::atomic<float>* outputParameter      = nullptr;
    std::atomic<float>* bypassParameter      = nullptr;

    std::vector<Detector> detectors;

    // Envelope history per channel, one flat block so prepareToPlay owns the
    // only allocation. Reading it one Tail behind the write head is what turns
    // the envelope into a decay detector.
    std::vector<float> envelopeHistory;
    int historySize = 0;
    int historyWrite = 0;

    // One-pole coefficients, derived from the sample rate in prepareToPlay so
    // the audio thread only multiplies and adds.
    float envelopeCoef   = 0.0f;
    float gainSmoothCoef = 0.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedThreshold;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDeReverbAudioProcessor)
};
