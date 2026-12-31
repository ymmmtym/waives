#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <complex>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* autoAlign = "autoAlign";
    inline constexpr const char* trim      = "trim";
    inline constexpr const char* polarity  = "polarity";
    inline constexpr const char* bypass    = "bypass";
}

/** Automatic stereo time and polarity aligner: cross-correlates the two input
    channels, delays the earlier one by the measured offset and can flip the
    polarity of the right channel. A two-microphone pair that arrives a few
    samples apart sums with comb filtering; aligning it restores the low end. */
class MyFirstAutoAlignerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstAutoAlignerAudioProcessor();
    ~MyFirstAutoAlignerAudioProcessor() override;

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
    /** Measured offset of the right channel relative to the left, in
        milliseconds. Positive means the right channel arrived late, so the left
        channel is the one that gets delayed. */
    double getDetectedDelayMs() const noexcept;
    /** Normalised cross-correlation at the detected offset: +1 is identical,
        -1 is the same signal with flipped polarity. */
    float getCorrelation() const noexcept;
    /** Longest offset the search covers, in milliseconds, at the current rate. */
    double getSearchRangeMs() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    enum PolarityMode
    {
        polarityAuto = 0,
        polarityNormal = 1,
        polarityInvert = 2
    };

private:
    static constexpr int fftOrder = 12;
    static constexpr int fftSize = 1 << fftOrder;
    static constexpr int windowLength = fftSize / 2;
    static constexpr int ringSize = 8192;
    static constexpr int measurementInterval = 8192;
    static constexpr float acceptanceThreshold = 0.6f;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void measure();
    float readRing (const std::array<float, ringSize>& ring, float delay) const noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* autoParameter     = nullptr;
    std::atomic<float>* trimParameter     = nullptr;
    std::atomic<float>* polarityParameter = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::dsp::FFT fft { fftOrder };
    std::vector<std::complex<float>> spectrumLeft;
    std::vector<std::complex<float>> spectrumRight;

    std::array<float, ringSize> ringLeft {};
    std::array<float, ringSize> ringRight {};
    int writeIndex = 0;
    int samplesSinceMeasurement = 0;

    // Audio-thread state: the last accepted measurement, in samples.
    float autoDelayLeft = 0.0f;
    float autoDelayRight = 0.0f;
    float detectedPolarity = 1.0f;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDelayLeft;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedDelayRight;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedPolarity;

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<float>  detectedLagSamples { 0.0f };
    std::atomic<float>  detectedCorrelation { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstAutoAlignerAudioProcessor)
};
