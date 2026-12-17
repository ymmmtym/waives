#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* time     = "time";
    inline constexpr const char* feedback = "feedback";
    inline constexpr const char* wow      = "wow";
    inline constexpr const char* tone     = "tone";
    inline constexpr const char* drive    = "drive";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* output   = "output";
    inline constexpr const char* bypass   = "bypass";
}

/** Tape echo: one delay tap per channel whose read position is modulated by
    wow and flutter, with a saturating, low-passed feedback path so each repeat
    is darker and softer than the last. */
class MyFirstTapeEchoAudioProcessor final : public juce::AudioProcessor
{
public:
    static constexpr int filtersPerChannel = 2;   // feedback high-pass + tone low-pass

    MyFirstTapeEchoAudioProcessor();
    ~MyFirstTapeEchoAudioProcessor() override;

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
    void updateFeedbackFilters (double sampleRate) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* timeParameter     = nullptr;
    std::atomic<float>* feedbackParameter = nullptr;
    std::atomic<float>* wowParameter      = nullptr;
    std::atomic<float>* toneParameter     = nullptr;
    std::atomic<float>* driveParameter    = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* outputParameter   = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    waives::dsp::DelayLine delayLine;
    std::array<std::array<waives::dsp::Biquad, filtersPerChannel>, 2> feedbackFilters;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTime;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedFeedback;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWow;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTone;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDrive;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;

    // Slow wow and fast flutter run on separate phases; the right channel reads
    // them a quarter cycle late, which is what makes the echo stereo.
    double wowPhase = 0.0;
    double flutterPhase = 0.0;
    int controlCounter = 0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstTapeEchoAudioProcessor)
};
