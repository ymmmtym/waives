#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr int maxSteps = 16;

    inline constexpr const char* rate      = "rate";
    inline constexpr const char* steps     = "steps";
    inline constexpr const char* mode      = "mode";
    inline constexpr const char* glide     = "glide";
    inline constexpr const char* resonance = "resonance";
    inline constexpr const char* drive     = "drive";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";

    inline juce::String stepID (int index) { return "step" + juce::String (index + 1); }
}

namespace waives::filterseq
{
    /** Topology-preserving state variable filter (Zavalishin / Simper). The
        coefficients are plain floats, so a cutoff that moves every sample
        cannot make the filter unstable the way a retuned biquad can. */
    struct StateVariableFilter
    {
        void reset() noexcept { ic1 = 0.0f; ic2 = 0.0f; }

        float process (float input, float g, float k, int mode) noexcept
        {
            const auto a1 = 1.0f / (1.0f + g * (g + k));
            const auto a2 = g * a1;
            const auto a3 = g * a2;

            const auto v3 = input - ic2;
            const auto v1 = a1 * ic1 + a2 * v3;
            const auto v2 = ic2 + a2 * ic1 + a3 * v3;

            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;

            if (mode == 1)
                return input - k * v1 - v2;   // high pass

            if (mode == 2)
                return k * v1;                // band pass, 0 dB at the centre

            return v2;                        // low pass
        }

        float ic1 = 0.0f;
        float ic2 = 0.0f;
    };
}

/** Tempo-synced step filter: every step carries its own cutoff, and the pattern
    loops on the host's grid. The steps share one resonance, drive and mix. */
class MyFirstFilterSequencerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstFilterSequencerAudioProcessor();
    ~MyFirstFilterSequencerAudioProcessor() override;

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
    int    getActiveStep()        const noexcept { return activeStep.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* rateParameter      = nullptr;
    std::atomic<float>* stepsParameter     = nullptr;
    std::atomic<float>* modeParameter      = nullptr;
    std::atomic<float>* glideParameter     = nullptr;
    std::atomic<float>* resonanceParameter = nullptr;
    std::atomic<float>* driveParameter     = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    std::array<std::atomic<float>*, ParamIDs::maxSteps> stepParameters {};

    std::array<waives::filterseq::StateVariableFilter, 2> filters;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedStep;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDrive;

    // Samples since the last step change, plus the step the pattern is on.
    double stepCounter = 0.0;
    int    stepIndex = 0;
    int    activeStepCount = ParamIDs::maxSteps;
    int    glideMilliseconds = -1;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };
    std::atomic<int> activeStep { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstFilterSequencerAudioProcessor)
};
