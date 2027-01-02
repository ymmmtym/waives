#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* leftToLeft   = "leftToLeft";
    inline constexpr const char* leftToRight  = "leftToRight";
    inline constexpr const char* rightToLeft  = "rightToLeft";
    inline constexpr const char* rightToRight = "rightToRight";
    inline constexpr const char* invertLeftToLeft   = "invertLeftToLeft";
    inline constexpr const char* invertLeftToRight  = "invertLeftToRight";
    inline constexpr const char* invertRightToLeft  = "invertRightToLeft";
    inline constexpr const char* invertRightToRight = "invertRightToRight";
    inline constexpr const char* bypass       = "bypass";
}

class MyFirstStereoMatrixAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstStereoMatrixAudioProcessor();
    ~MyFirstStereoMatrixAudioProcessor() override;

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

    // Gain and polarity of one matrix cell, read once per block.
    float cellGain (std::atomic<float>* gainDb, std::atomic<float>* invert) const noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* leftToLeftParameter   = nullptr;
    std::atomic<float>* leftToRightParameter  = nullptr;
    std::atomic<float>* rightToLeftParameter  = nullptr;
    std::atomic<float>* rightToRightParameter = nullptr;
    std::atomic<float>* invertLeftToLeftParameter   = nullptr;
    std::atomic<float>* invertLeftToRightParameter  = nullptr;
    std::atomic<float>* invertRightToLeftParameter  = nullptr;
    std::atomic<float>* invertRightToRightParameter = nullptr;
    std::atomic<float>* bypassParameter       = nullptr;

    // Gains are smoothed in the linear domain: a matrix change is a level
    // change, so smoothing dB would sweep the wrong way near the bottom.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLeftToLeft;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLeftToRight;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRightToLeft;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRightToRight;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstStereoMatrixAudioProcessor)
};
