#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* rate   = "rate";
    inline constexpr const char* shape  = "shape";
    inline constexpr const char* depth  = "depth";
    inline constexpr const char* curve  = "curve";
    inline constexpr const char* offset = "offset";
    inline constexpr const char* smooth = "smooth";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstVolumeShaperAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstVolumeShaperAudioProcessor();
    ~MyFirstVolumeShaperAudioProcessor() override;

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
    /** Gain applied to the last processed sample. */
    float getCurrentGain() const noexcept { return currentGain.load (std::memory_order_relaxed); }

    /** Envelope the editor draws for the current shape, curve and depth. */
    float computeEnvelope (float phaseInCycle) const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter   = nullptr;
    std::atomic<float>* shapeParameter  = nullptr;
    std::atomic<float>* depthParameter  = nullptr;
    std::atomic<float>* curveParameter  = nullptr;
    std::atomic<float>* offsetParameter = nullptr;
    std::atomic<float>* smoothParameter = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    // Depth and mix are smoothed so knob moves sweep instead of stepping.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDepth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // 0..1 through the current cycle. Kept between blocks so a stopped
    // transport keeps moving at the last tempo.
    double cyclePhase = 0.0;
    double lastBpm = 120.0;

    // One-pole slew applied to the gain, which turns the wrap at the end of a
    // cycle into a fast fade instead of a step.
    float envelope = 1.0f;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<float>  currentGain       { 1.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVolumeShaperAudioProcessor)
};
