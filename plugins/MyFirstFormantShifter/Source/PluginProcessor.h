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
    inline constexpr const char* shift  = "shift";
    inline constexpr const char* mix    = "mix";
    inline constexpr const char* bypass = "bypass";
}

class MyFirstFormantShifterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstFormantShifterAudioProcessor();
    ~MyFirstFormantShifterAudioProcessor() override;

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
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    // 1024-sample frames at 75 % overlap give 47 Hz bins at 48 kHz, which is
    // fine enough to move a formant; the reconstruction of a sample is complete
    // one frame minus one hop after it was captured.
    static constexpr int fftOrder       = 10;
    static constexpr int fftSize        = 1 << fftOrder;
    static constexpr int hopSize        = fftSize / 4;
    static constexpr int numBins        = fftSize / 2 + 1;
    static constexpr int latencySamples = fftSize - 1;
    static constexpr int maxChannels    = 2;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void processFrame (int channel, float ratio) noexcept;
    void resetFrames() noexcept;

    void pushOutput (int channel, float value) noexcept;
    float popOutput (int channel) noexcept;

    struct ChannelState
    {
        // The last fftSize input samples, written as a ring.
        std::vector<float> ring;
        int ringWrite = 0;
        int pending = 0;

        // Overlap-add accumulator for the frame being reconstructed.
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

    std::atomic<float>* shiftParameter  = nullptr;
    std::atomic<float>* mixParameter    = nullptr;
    std::atomic<float>* bypassParameter = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedRatio;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

    // The ratio the frame being built uses; it is advanced once per sample so a
    // moving SHIFT glides instead of stepping.
    float frameRatio = 1.0f;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> fftData;          // 2 * fftSize, interleaved complex
    std::vector<float> window;           // fftSize
    std::vector<float> magnitude;        // numBins, the unwarped frame
    float overlapNormalisation = 1.0f;
    float inverseTransformScale = 1.0f;

    std::array<ChannelState, maxChannels> channels;
    bool framesPrepared = false;

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstFormantShifterAudioProcessor)
};
