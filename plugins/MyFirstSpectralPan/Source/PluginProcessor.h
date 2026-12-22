#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowCrossover  = "lowCrossover";
    inline constexpr const char* highCrossover = "highCrossover";
    inline constexpr const char* lowPan        = "lowPan";
    inline constexpr const char* midPan        = "midPan";
    inline constexpr const char* highPan       = "highPan";
    inline constexpr const char* output        = "output";
    inline constexpr const char* bypass        = "bypass";
}

/** Three-band frequency-dependent panner.

    A pair of subtractive crossovers splits the input into low / mid / high and
    each band gets its own balance control, so one band can be moved in the
    stereo field without touching the others.
*/
class MyFirstSpectralPanAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpectralPanAudioProcessor();
    ~MyFirstSpectralPanAudioProcessor() override;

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
    void applyCrossovers (double lowHz, double highHz, bool resetState) noexcept;

    // Two cascaded Butterworth sections per corner give a Linkwitz-Riley
    // 4th-order slope. Each band is filtered on its own (no subtraction), so a
    // band really is band-limited and panning one leaves the others alone.
    struct ChannelSplit
    {
        waives::dsp::Biquad lowA, lowB;
        waives::dsp::Biquad midHighA, midHighB, midLowA, midLowB;
        waives::dsp::Biquad highA, highB;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowCrossoverParameter  = nullptr;
    std::atomic<float>* highCrossoverParameter = nullptr;
    std::atomic<float>* lowPanParameter        = nullptr;
    std::atomic<float>* midPanParameter        = nullptr;
    std::atomic<float>* highPanParameter       = nullptr;
    std::atomic<float>* outputParameter        = nullptr;
    std::atomic<float>* bypassParameter        = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedLowPan;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidPan;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedHighPan;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputDb;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::array<ChannelSplit, 2> splits;

    double lowCrossoverHz  = -1.0;
    double highCrossoverHz = -1.0;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectralPanAudioProcessor)
};
