#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* predelay = "predelay";
    inline constexpr const char* decay    = "decay";
    inline constexpr const char* damping  = "damping";
    inline constexpr const char* lowCut   = "lowcut";
    inline constexpr const char* mod      = "mod";
    inline constexpr const char* width    = "width";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* output   = "output";
    inline constexpr const char* bypass   = "bypass";
}

/** Plate reverb built from the Dattorro topology: four input diffusers feed a
    pair of cross-coupled tanks, each with a modulated delay, two allpasses and
    a damping low-pass. It sounds denser and brighter than the FDN reverb and
    stays allocation-free while the knobs move. */
class MyFirstPlateReverbAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstPlateReverbAudioProcessor();
    ~MyFirstPlateReverbAudioProcessor() override;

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

    struct Allpass
    {
        void prepare (int delaySamples, float coefficient);
        void reset() noexcept;

        float process (float x) noexcept;
        int getLength() const noexcept { return length; }

        waives::dsp::DelayLine line;
        int length = 1;
        float gain = 0.5f;
    };

    struct TankBranch
    {
        void prepare (int newModulatedLength, int allpass1Length, float allpass1Gain,
                      int newDelay2Length, int allpass2Length, float allpass2Gain,
                      int maximumModulationSamples);
        void reset() noexcept;

        // Returns the branch output that feeds the other tank; d1/d2/a1/a2 are
        // the taps the stereo output is built from.
        float process (float x, float modulationOffset, float dampingCoefficient,
                       float& d1, float& d2, float& a1, float& a2) noexcept;

        int getLoopLength() const noexcept;

        waives::dsp::DelayLine modulatedDelay;
        Allpass allpass1;
        waives::dsp::DelayLine delay2;
        Allpass allpass2;

        int modulatedLength = 1;
        int delay2Length = 1;
        float dampingState = 0.0f;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* predelayParameter = nullptr;
    std::atomic<float>* decayParameter    = nullptr;
    std::atomic<float>* dampingParameter  = nullptr;
    std::atomic<float>* lowCutParameter   = nullptr;
    std::atomic<float>* modParameter      = nullptr;
    std::atomic<float>* widthParameter    = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* outputParameter   = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    waives::dsp::DelayLine preDelayLine;
    Allpass diffusers[4];
    TankBranch tankLeft;
    TankBranch tankRight;

    waives::dsp::Biquad lowCutFilter;
    float dcPreviousInput = 0.0f;
    float dcPreviousOutput = 0.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPredelaySamples;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedModulation;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDecayGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDampingCoefficient;

    double lfoPhaseLeft = 0.0;
    double lfoPhaseRight = 0.0;

    float leftBranchOutput = 0.0f;
    float rightBranchOutput = 0.0f;

    int maximumModulationSamples = 1;
    int totalLoopSamples = 1;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstPlateReverbAudioProcessor)
};
