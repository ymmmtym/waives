#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "WaivesDsp.h"

#include <atomic>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* lowGain  = "lowGain";
    inline constexpr const char* lowFreq  = "lowFreq";
    inline constexpr const char* bellGain = "bellGain";
    inline constexpr const char* bellFreq = "bellFreq";
    inline constexpr const char* bellQ    = "bellQ";
    inline constexpr const char* highGain = "highGain";
    inline constexpr const char* highFreq = "highFreq";
    inline constexpr const char* output   = "output";
    inline constexpr const char* bypass   = "bypass";
}

/** One-pole smoother driven once per STFT frame. juce::SmoothedValue counts
    samples, and the bin gains are retuned every hop, so the controls need a
    ramp measured in frames instead. */
struct FrameSmoother
{
    void setCoefficient (double coefficient) noexcept { smoothing = (float) coefficient; }
    void reset (float value) noexcept { current = target = value; }
    void setTarget (float value) noexcept { target = value; }
    void advance() noexcept { current += smoothing * (target - current); }
    float getCurrentValue() const noexcept { return current; }

private:
    float current = 0.0f;
    float target = 0.0f;
    float smoothing = 0.4f;
};

/** Three-band linear-phase EQ: low shelf, bell and high shelf applied to the
    magnitude spectrum of an overlap-add STFT, so every band has zero phase
    shift and parallel bands sum without cancellation. */
class MyFirstLinearPhaseEQAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstLinearPhaseEQAudioProcessor();
    ~MyFirstLinearPhaseEQAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;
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
    static constexpr int fftOrder = 10;
    static constexpr int fftSize  = 1 << fftOrder;
    static constexpr int hopSize  = fftSize / 2;

    static constexpr int latencySamples() noexcept { return fftSize; }

    /** Magnitude of the EQ at one frequency, for the editor's curve. */
    static float responseDb (float frequency,
                             float lowGainDb, float lowFrequency,
                             float bellGainDb, float bellFrequency, float bellQ,
                             float highGainDb, float highFrequency,
                             double sampleRate) noexcept;

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void renderFrame();
    void updateBinGains (double sampleRate);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* lowGainParameter  = nullptr;
    std::atomic<float>* lowFreqParameter  = nullptr;
    std::atomic<float>* bellGainParameter = nullptr;
    std::atomic<float>* bellFreqParameter = nullptr;
    std::atomic<float>* bellQParameter    = nullptr;
    std::atomic<float>* highGainParameter = nullptr;
    std::atomic<float>* highFreqParameter = nullptr;
    std::atomic<float>* outputParameter   = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::dsp::FFT fft { fftOrder };

    // One frame of complex data (2 * fftSize floats), shared by the channels.
    std::vector<float> fftBuffer;
    std::vector<float> window;

    std::vector<float> inputRing;    // channels * fftSize
    std::vector<float> overlap;      // channels * fftSize
    std::vector<float> outputRing;   // channels * 2 * fftSize

    std::vector<float> binGain;      // fftSize / 2 + 1
    std::vector<float> cosine;
    std::vector<float> sine;
    std::vector<float> cosine2;
    std::vector<float> sine2;

    waives::dsp::DelayLine dryDelay;

    FrameSmoother smoothedLowGain;
    FrameSmoother smoothedLowFreq;
    FrameSmoother smoothedBellGain;
    FrameSmoother smoothedBellFreq;
    FrameSmoother smoothedBellQ;
    FrameSmoother smoothedHighGain;
    FrameSmoother smoothedHighFreq;
    FrameSmoother smoothedOutputGain;

    // The dry/wet crossfade runs per sample, so it can use JUCE's smoother.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    int inputWrite = 0;
    int sinceFrame = 0;
    int outputWrite = 0;
    int outputRead = 0;
    int activeChannels = 0;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int> currentBlockSize { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstLinearPhaseEQAudioProcessor)
};
