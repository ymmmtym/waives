#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* midDrive  = "midDrive";
    inline constexpr const char* sideDrive = "sideDrive";
    inline constexpr const char* character = "character";
    inline constexpr const char* tone      = "tone";
    inline constexpr const char* autoGain  = "autoGain";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* output    = "output";
    inline constexpr const char* bypass    = "bypass";
}

/** Mid/side saturator: the stereo signal is encoded into mid and side, each
    half is driven into a selectable curve on its own, and the two are decoded
    back. Driving the mid thickens the centre without widening the image;
    driving the side adds harmonic width without touching a centred vocal. The
    nonlinear stages run at 2x the session rate so their harmonics do not fold
    back into the audible band. */
class MyFirstMidSideSaturatorAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMidSideSaturatorAudioProcessor();
    ~MyFirstMidSideSaturatorAudioProcessor() override;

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
    int    getLatency()           const noexcept { return latencySamples; }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void processChunk (juce::AudioBuffer<float>& buffer, int start, int length,
                       int numChannels, int characterIndex, bool automaticGain);

    static float saturateSample (float sample, int characterIndex) noexcept;
    static float applyCurve (float sample, float driveGain, int characterIndex,
                             bool automaticGain) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* midDriveParameter  = nullptr;
    std::atomic<float>* sideDriveParameter = nullptr;
    std::atomic<float>* characterParameter = nullptr;
    std::atomic<float>* toneParameter      = nullptr;
    std::atomic<float>* autoGainParameter  = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* outputParameter    = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;

    // Sized in prepareToPlay() so processBlock() never allocates.
    juce::AudioBuffer<float> wetBuffer;
    juce::AudioBuffer<float> dryDelayBuffer;
    int dryDelayWriteIndex = 0;

    // Tone low band per channel.
    std::array<float, 2> toneLowState {};
    // DC blocker state, indexed 0 = mid, 1 = side.
    std::array<float, 2> dcInputState {};
    std::array<float, 2> dcOutputState {};

    float toneCoefficient = 0.0f;
    int latencySamples = 0;
    int maximumBlockSize = 1;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMidGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedSideGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedTone;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedOutputGain;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMidSideSaturatorAudioProcessor)
};
