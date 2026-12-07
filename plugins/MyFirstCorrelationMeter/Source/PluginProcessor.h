#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* window = "window";
}

/** Read-only meter: audio passes through bit-exact while the processor tracks
    the normalised correlation between the left and right channels and the
    side/mid energy split (stereo width). */
class MyFirstCorrelationMeterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstCorrelationMeterAudioProcessor();
    ~MyFirstCorrelationMeterAudioProcessor() override;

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
    /** Normalised correlation in [-1, 1]. +1 is mono, -1 is fully out of phase
        and 0 is uncorrelated. Silence reports 0 rather than a NaN. */
    float getCorrelation() const noexcept;

    /** Side energy as a percentage of mid plus side energy: 0 % for a mono
        source, 50 % for a single-sided source, 100 % for a fully inverted one. */
    float getStereoWidthPercent() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void analyseBlock (const juce::AudioBuffer<float>& buffer);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* windowParameter = nullptr;

    // Leaky sums of L*L, R*R and L*R. Only the ratio between them is used, so
    // they need no normalisation and never allocate.
    double sumLeft = 0.0;
    double sumRight = 0.0;
    double sumCross = 0.0;

    std::atomic<float> correlation { 0.0f };
    std::atomic<float> stereoWidthPercent { 0.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstCorrelationMeterAudioProcessor)
};
