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
    inline constexpr const char* freeze = "freeze";
    inline constexpr const char* blur   = "blur";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

// Short-time Fourier transform freeze. While FREEZE is on the magnitude and
// phase of every bin are held at the last analysed frame and resynthesised, so
// a note or a chord turns into a sustained pad. BLUR smooths the held
// magnitudes across neighbouring bins for a softer, less metallic tone.
class MyFirstSpectralFreezeAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstSpectralFreezeAudioProcessor();
    ~MyFirstSpectralFreezeAudioProcessor() override;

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
    /** How much of the held spectrum is in the output right now, 0..1. */
    float getFreezeAmount() const noexcept { return freezeAmountPublished.load (std::memory_order_relaxed); }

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

    /** Analyses one hop and queues one hop of output. The freeze amount is
        advanced here once per hop, on channel 0 only, so both channels see the
        same crossfade. */
    void processFrame (int channel, float targetFreeze, float blurAmount,
                       float freezeSmoothing) noexcept;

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

        // The held spectrum: complex bins captured from the last live frame
        // plus their magnitudes, which BLUR works on.
        std::vector<float> heldReal;
        std::vector<float> heldImaginary;
        std::vector<float> heldMagnitude;
        std::vector<float> blurScratch;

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

    std::atomic<float>* freezeParameter = nullptr;
    std::atomic<float>* blurParameter   = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    // Ramped over 30 ms of hops so engaging FREEZE does not click.
    float freezeAmount = 0.0f;
    std::atomic<float> freezeAmountPublished { 0.0f };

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstSpectralFreezeAudioProcessor)
};
