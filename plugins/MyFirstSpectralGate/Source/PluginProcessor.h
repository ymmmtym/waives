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
    inline constexpr const char* threshold = "threshold";
    inline constexpr const char* reduction = "reduction";
    inline constexpr const char* release   = "release";
    inline constexpr const char* mix       = "mix";
    inline constexpr const char* bypass    = "bypass";
}

// Short-time Fourier transform gate. Every frame the magnitude of each bin is
// compared with the threshold and the bins below it are attenuated, so a steady
// noise floor is removed without touching the loud parts of the signal.
class MyFirstSpectralGateAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpectralGateAudioProcessor();
    ~MyFirstSpectralGateAudioProcessor() override;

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
    /** Deepest bin attenuation since the last call, in positive decibels.
        Reading it clears it, so the editor's timer owns the meter ballistics. */
    float getReductionDb() const noexcept;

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

private:
    static constexpr int numBins = fftSize / 2 + 1;
    static constexpr int maxChannels = 2;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void resetFrames() noexcept;

    /** Analyses one hop, applies the per-bin gains and queues one hop of
        output. Returns the deepest attenuation applied in this frame. */
    float processFrame (int channel, float thresholdDb, float reductionDb,
                        float magnitudeRelease, float gainSmoothing) noexcept;

    void pushOutput (int channel, float value) noexcept;
    float popOutput (int channel) noexcept;

    struct ChannelState
    {
        // The last fftSize input samples, written as a ring.
        std::vector<float> ring;
        int ringWrite = 0;
        int pending = 0;

        // Overlap-add accumulator for the current frame.
        std::vector<float> overlap;

        // Per-bin magnitude and gain, carried between frames.
        std::vector<float> magnitude;
        std::vector<float> gain;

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

    std::atomic<float>* thresholdParameter = nullptr;
    std::atomic<float>* reductionParameter = nullptr;
    std::atomic<float>* releaseParameter   = nullptr;
    std::atomic<float>* mixParameter       = nullptr;
    std::atomic<float>* bypassParameter    = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftData;          // 2 * fftSize, interleaved complex
    std::vector<float> window;           // fftSize
    float windowSum = 0.0f;
    float overlapNormalisation = 1.0f;
    float inverseTransformScale = 1.0f;

    std::array<ChannelState, maxChannels> channels;
    bool framesPrepared = false;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    mutable std::atomic<float> reductionPeakDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectralGateAudioProcessor)
};
