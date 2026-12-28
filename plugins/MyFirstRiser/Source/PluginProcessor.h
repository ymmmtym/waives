#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* source         = "source";
    inline constexpr const char* rate           = "rate";
    inline constexpr const char* startFrequency = "startFrequency";
    inline constexpr const char* endFrequency   = "endFrequency";
    inline constexpr const char* resonance      = "resonance";
    inline constexpr const char* shape          = "shape";
    inline constexpr const char* width          = "width";
    inline constexpr const char* level          = "level";
    inline constexpr const char* mix            = "mix";
    inline constexpr const char* bypass         = "bypass";
}

// A repeating upward sweep: a resonant band pass climbs from the start to the
// end frequency while its amplitude swells, fed by noise, a tone, or both. It
// is a generator, so Mix blends the input against the sweep and a fully wet
// mix replaces the input.
class MyFirstRiserAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstRiserAudioProcessor();
    ~MyFirstRiserAudioProcessor() override;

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

    /** The cutoff of the last coefficient update, for the sweep display and the
        headless tests. */
    float getCurrentCutoffHz() const noexcept { return currentCutoffHz.load (std::memory_order_relaxed); }

    /** Where the sweep currently is, in cycles (0 .. 1). */
    float getSweepPhase() const noexcept { return sweepPhasePublic.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void updateSweep (double phase, double startHz, double endHz, double exponent,
                      double resonanceQ, double sampleRate) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* sourceParameter         = nullptr;
    std::atomic<float>* rateParameter           = nullptr;
    std::atomic<float>* startFrequencyParameter = nullptr;
    std::atomic<float>* endFrequencyParameter   = nullptr;
    std::atomic<float>* resonanceParameter      = nullptr;
    std::atomic<float>* shapeParameter          = nullptr;
    std::atomic<float>* widthParameter          = nullptr;
    std::atomic<float>* levelParameter          = nullptr;
    std::atomic<float>* mixParameter            = nullptr;
    std::atomic<float>* bypassParameter         = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLevelDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    std::array<waives::dsp::Biquad, 2> bandPassFilters;
    std::array<waives::dsp::Noise, 2> noiseSources;

    // The right tone is read a fraction of a cycle ahead of the left one, which
    // is what turns Width into stereo motion rather than a level change.
    double tonePhase = 0.0;
    double sweepPhase = 0.0;

    std::atomic<float>  currentCutoffHz  { 0.0f };
    std::atomic<float>  sweepPhasePublic { 0.0f };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstRiserAudioProcessor)
};
