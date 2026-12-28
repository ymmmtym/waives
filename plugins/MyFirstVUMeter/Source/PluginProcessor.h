#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* calibration = "calibration";
}

/** Read-only stereo meter: the audio passes through bit-exact while each
    channel gets a VU reading (300 ms RMS integration, referenced to the
    calibration level) and a held sample peak. */
class MyFirstVUMeterAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstVUMeterAudioProcessor();
    ~MyFirstVUMeterAudioProcessor() override;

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
    /** Current VU reading in VU units (0 VU at the calibration level). The
        result is clamped to [-60, +6] so the editor can draw it directly. */
    float getVuLevel (int channel) const noexcept;

    /** Held sample peak in dBFS since the previous call. Reading it clears the
        hold, which is what the editor's 30 Hz timer expects. */
    float readPeakDb (int channel) noexcept;

    /** Calibration level: the dBFS RMS that reads 0 VU. */
    float getCalibrationDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void measure (const juce::AudioBuffer<float>& buffer);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* calibrationParameter = nullptr;

    // Audio-thread state; only published to the atomics below while processing.
    float meanSquare[2] { 0.0f, 0.0f };
    double smoothingCoefficient = 0.0;

    std::atomic<float> vuLevel[2] { 0.0f, 0.0f };
    std::atomic<float> peakHold[2] { 0.0f, 0.0f };

    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstVUMeterAudioProcessor)
};
