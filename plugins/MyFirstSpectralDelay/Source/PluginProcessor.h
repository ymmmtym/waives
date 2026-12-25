#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* delay    = "delay";
    inline constexpr const char* spread   = "spread";
    inline constexpr const char* feedback = "feedback";
    inline constexpr const char* tone     = "tone";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

// Short-time Fourier transform delay. Analysed bins are written into a ring of
// past frames and every bin is read back at its own delay, so the low and high
// ends of the signal echo at different times (SPREAD tilts those delay times
// across the spectrum). FEEDBACK recirculates the delayed spectrum, which turns
// a single hit into a decaying cloud that spreads out in time.
class MyFirstSpectralDelayAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpectralDelayAudioProcessor();
    ~MyFirstSpectralDelayAudioProcessor() override;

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

    // Frame geometry, exposed so the tests can reason about the reported latency.
    static constexpr int fftOrder = 10;
    static constexpr int fftSize  = 1 << fftOrder;          // 1024
    static constexpr int hopSize  = fftSize / 4;            // 256, 75 % overlap
    // The oldest hop of a frame can only be emitted once the whole window has
    // arrived, so the wet path is fftSize - 1 samples behind the input.
    static constexpr int latencySamples = fftSize - 1;

    // Delay times are counted in whole hops, so this is the longest delay the
    // ring of past frames can hold.
    static constexpr int maxHistoryFrames = 320;

private:
    static constexpr int numBins = fftSize / 2 + 1;
    static constexpr int maxChannels = 2;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void resetFrames() noexcept;

    /** Analyses one hop, reads every bin back at its own delay and queues one
        hop of output. The delay times are worked out once per frame, not per
        sample. */
    void processFrame (int channel, float delaySamples, float spread,
                       float feedback) noexcept;

    void updateTiltGains (float tone) noexcept;

    void pushOutput (int channel, float value) noexcept;
    float popOutput (int channel) noexcept;

    struct ChannelState
    {
        // The last fftSize input samples, written as a ring.
        std::vector<float> ring;
        int ringWrite = 0;
        int pending = 0;

        // Complex bins of the past maxHistoryFrames frames, stored frame-major.
        std::vector<float> historyReal;
        std::vector<float> historyImaginary;
        int historyWrite = 0;

        // Overlap-add accumulator for the current frame.
        std::vector<float> overlap;

        // Completed hops waiting to be written to the output.
        std::vector<float> output;
        int outputRead = 0;
        int outputWrite = 0;
        int outputCount = 0;

        // The dry path, delayed by the same amount as the STFT.
        std::vector<float> dry;
        int dryIndex = 0;
    };

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* delayParameter    = nullptr;
    std::atomic<float>* spreadParameter   = nullptr;
    std::atomic<float>* feedbackParameter = nullptr;
    std::atomic<float>* toneParameter     = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftData;          // 2 * fftSize, interleaved complex
    std::vector<float> window;           // fftSize
    std::vector<float> tiltGains;        // numBins
    // One hop of phase advance per bin: the two frames a fractional delay reads
    // are one hop apart, so without this the blend cancels a steady tone.
    std::vector<float> hopRotationReal;  // numBins
    std::vector<float> hopRotationImaginary;
    float windowSum = 0.0f;
    float overlapNormalisation = 1.0f;
    float inverseTransformScale = 1.0f;

    std::array<ChannelState, maxChannels> channels;
    bool framesPrepared = false;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectralDelayAudioProcessor)
};
