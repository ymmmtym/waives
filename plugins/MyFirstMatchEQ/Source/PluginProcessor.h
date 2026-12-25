#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* learnReference = "learnReference";
    inline constexpr const char* learnSource    = "learnSource";
    inline constexpr const char* amount         = "amount";
    inline constexpr const char* output         = "output";
    inline constexpr const char* clear          = "clear";
    inline constexpr const char* bypass         = "bypass";
}

class MyFirstMatchEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMatchEQAudioProcessor();
    ~MyFirstMatchEQAudioProcessor() override;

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
    static constexpr int numBands = 16;

    /** Band centre in Hz, or 0 before prepareToPlay(). */
    float getBandFrequency (int band) const noexcept;
    /** Correction currently applied to a band, in dB (message thread). */
    float getCurveDb (int band) const noexcept;
    bool  hasReference() const noexcept { return referenceLearned.load (std::memory_order_relaxed); }
    bool  hasSource()    const noexcept { return sourceLearned.load (std::memory_order_relaxed); }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void resetCurves() noexcept;
    void updateCurve (bool learnRef, bool learnSource, float amountNow) noexcept;
    void buildBellSolution (double sampleRate) noexcept;
    static float responseDb (const waives::dsp::Coefficients& coefficients,
                             double sampleRate, double frequency) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* learnReferenceParameter = nullptr;
    std::atomic<float>* learnSourceParameter    = nullptr;
    std::atomic<float>* amountParameter         = nullptr;
    std::atomic<float>* outputParameter         = nullptr;
    std::atomic<float>* clearParameter          = nullptr;
    std::atomic<float>* bypassParameter         = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedAmount;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // One band-pass per band measures the level of the incoming material, so a
    // reference and a source learned through the same filters compare directly.
    std::array<waives::dsp::Biquad, (size_t) numBands> analysisFilters;
    std::array<std::array<waives::dsp::Biquad, (size_t) numBands>, 2> applyFilters;

    std::array<float, (size_t) numBands> bandFrequencies {};
    std::array<float, (size_t) numBands> bandEnergy {};
    std::array<float, (size_t) numBands> referenceDb {};
    std::array<float, (size_t) numBands> sourceDb {};
    std::array<float, (size_t) numBands> curveDb {};
    // The bells overlap, so the gain of one band is heard by its neighbours.
    // bellSolution is the inverse of that overlap: the curve is a request for the
    // response at the band centres, and the solution is the bell gain that gets
    // there.
    std::array<std::array<float, (size_t) numBands>, (size_t) numBands> bellSolution {};
    std::array<std::atomic<float>, (size_t) numBands> publishedCurve;

    float energyCoefficient = 0.0f;
    bool  referenceHeld = false;
    bool  sourceHeld = false;
    bool  curveWasFlat = true;
    bool  clearWasHeld = false;

    std::atomic<bool> referenceLearned { false };
    std::atomic<bool> sourceLearned { false };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMatchEQAudioProcessor)
};
