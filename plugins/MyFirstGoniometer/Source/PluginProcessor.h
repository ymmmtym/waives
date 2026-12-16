#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* zoom  = "zoom";
    inline constexpr const char* decay = "decay";
    inline constexpr const char* hold  = "hold";
}

/** Read-only stereo vectorscope. The audio is passed through bit-exact; the
    processor only rotates every input pair into mid/side coordinates for the
    editor and tracks the correlation and width meters.

    Mono material lands on the vertical axis and a fully inverted pair on the
    horizontal axis, which is the layout every goniometer uses.
*/
class MyFirstGoniometerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstGoniometerAudioProcessor();
    ~MyFirstGoniometerAudioProcessor() override;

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
    /** Normalised correlation in [-1, 1]. +1 is mono, -1 is fully out of phase
        and 0 is uncorrelated. Silence reports 0 rather than a NaN. */
    float getCorrelation() const noexcept;

    /** The largest |correlation| seen recently, kept for the hold time before
        falling back towards the current value. */
    float getPeakCorrelation() const noexcept;

    /** Side energy as a percentage of mid plus side energy: 0 % for a mono
        source and 100 % for a fully inverted one. */
    float getStereoWidthPercent() const noexcept;

    /** Message thread. Copies the newest mid/side points (x = side, y = mid,
        both in [-1, 1]) into `dest` and returns how many were written. Older
        points that do not fit are dropped so the scope always shows the
        present. */
    int pullDisplayPoints (juce::Point<float>* dest, int maxPoints) noexcept;

    /** Drops the buffered points, e.g. when the host re-prepares. */
    void resetDisplayPoints() noexcept;

    static constexpr int displayCapacity = 4096;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void analyseBlock (const juce::AudioBuffer<float>& buffer);
    void updatePeakHold (float newCorrelation, int numSamples, double sampleRate) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* zoomParameter  = nullptr;
    std::atomic<float>* decayParameter = nullptr;
    std::atomic<float>* holdParameter  = nullptr;

    // Leaky sums of L*L, R*R and L*R. Only the ratios between them are used, so
    // they need no normalisation and never allocate.
    double sumLeft = 0.0;
    double sumRight = 0.0;
    double sumCross = 0.0;

    std::atomic<float> correlation { 0.0f };
    std::atomic<float> peakCorrelation { 0.0f };
    std::atomic<float> stereoWidthPercent { 0.0f };

    // Peak-hold ballistics; only touched on the audio thread.
    float heldPeak = 0.0f;
    double holdRemainingSamples = 0.0;

    std::array<juce::Point<float>, displayCapacity> displayPoints {};
    juce::AbstractFifo displayFifo { displayCapacity };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstGoniometerAudioProcessor)
};
