#pragma once

#include "PeakResponse.h"
#include "SpectrumAnalyzer.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>

// Parameter IDs are written into saved sessions and automation data, so they
// must never change once a version has been released.
namespace ParamIDs
{
    inline constexpr int numBands = waives::peak::maxBands;

    // Band 1 keeps the unsuffixed IDs released in v0.1.0, so a session saved by
    // the one-band build restores into band 1 with no migration; bands 2..8
    // append their number.
    inline constexpr std::array<const char*, numBands> frequency {
        "freq", "freq2", "freq3", "freq4", "freq5", "freq6", "freq7", "freq8"
    };
    inline constexpr std::array<const char*, numBands> gain {
        "gain", "gain2", "gain3", "gain4", "gain5", "gain6", "gain7", "gain8"
    };
    inline constexpr std::array<const char*, numBands> q {
        "q", "q2", "q3", "q4", "q5", "q6", "q7", "q8"
    };

    // Added after the first release, so it goes last: hosts match automation by
    // parameter index within the same version hint.
    inline constexpr const char* bypass       = "bypass";
    inline constexpr std::array<const char*, numBands> bandBypass
    {
        "bypass1", "bypass2", "bypass3", "bypass4",
        "bypass5", "bypass6", "bypass7", "bypass8"
    };

    // Added in v0.5.0, so it sorts after everything published before it.
    inline constexpr const char* oversampling = "oversampling";
}

class MyFirstMasteringEQAudioProcessor final : public juce::AudioProcessor,
                                               private juce::Timer
{
public:
    MyFirstMasteringEQAudioProcessor();
    ~MyFirstMasteringEQAudioProcessor() override;

    //==========================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    using juce::AudioProcessor::processBlock;   // keep the double-precision overload visible
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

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
    // Written by the audio thread, read by the editor's timer.
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }
    int    getCurrentBlockSize()  const noexcept { return currentBlockSize.load (std::memory_order_relaxed); }
    int    getActiveChannelCount() const noexcept { return activeChannels.load (std::memory_order_relaxed); }

    /** Applies one of the factory presets (see getProgramName()). */
    void applyFactoryPreset (int index);

    /** Solos one band: the others fade out, and fade back in when the solo ends.
        -1 clears it. Deliberately not saved in the session - it is a listening
        aid, not part of the sound. */
    void setSoloBand (int band) noexcept;
    int getSoloBand() const noexcept { return soloBand.load (std::memory_order_relaxed); }

    /** A/B compare. Each slot holds a snapshot of every parameter; the active
        slot is whatever the parameters currently hold. Switching stores the live
        values into the outgoing slot and recalls the incoming one, so the two
        settings can be compared without losing either. Message thread only: the
        audio thread just keeps reading the parameter atomics. */
    int  getActiveAbSlot() const noexcept { return activeAbSlot.load (std::memory_order_relaxed); }
    void setActiveAbSlot (int slot);
    /** Copies the live values into the other slot, the usual "match B to A". */
    void copyActiveAbSlotToOther();

    //==========================================================================
    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

    /** Written by the audio thread, read by the editor's graph. */
    waives::spectrum::Analyzer& getSpectrumAnalyzer() noexcept { return spectrumAnalyzer; }

    /** 1, 2 or 4: the factor the bands run at. */
    int getOversamplingFactor() const noexcept { return activeOversamplingFactor.load (std::memory_order_relaxed); }

    /** The sample rate the bands are designed for: the session rate times the
        oversampling factor. */
    double getProcessingSampleRate() const noexcept
    {
        return processingSampleRate.load (std::memory_order_relaxed);
    }

    /** The latency the plugin reports. Safe to read from any thread, unlike
        AudioProcessor::getLatencySamples(). */
    int getReportedLatency() const noexcept
    {
        return reportedLatency.load (std::memory_order_relaxed);
    }

    /** Hands `reportedLatency` to the host. Only the message thread may call it:
        setLatencySamples() walks the listener list under a lock. The internal
        timer calls it ten times a second. */
    void publishLatency() noexcept;

private:
    // Biquad in transposed direct form II. Plain floats only, so retuning and
    // processing it never allocates or touches a reference count.
    struct Biquad
    {
        void setCoefficients (const std::array<float, 5>& normalised) noexcept
        {
            b0 = normalised[0];
            b1 = normalised[1];
            b2 = normalised[2];
            a1 = normalised[3];
            a2 = normalised[4];
        }

        void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }

        float processSample (float x) noexcept
        {
            const auto y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }

    private:
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
    };

    // One band of the serial chain: its three parameters, the ramp that keeps
    // knob moves click-free, and the biquad per channel.
    struct BandState
    {
        std::atomic<float>* frequencyParameter = nullptr;
        std::atomic<float>* gainParameter      = nullptr;
        std::atomic<float>* qParameter         = nullptr;
        std::atomic<float>* bypassParameter    = nullptr;

        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedFrequency;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>         smoothedGainDb;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> smoothedQ;

        // 1 = the band is heard, 0 = it is bypassed or muted by a solo. Fading
        // between the two keeps a band switch out of the output.
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMix;

        std::array<Biquad, 2> filters;

        bool isSmoothing() const noexcept
        {
            return smoothedFrequency.isSmoothing()
                || smoothedGainDb.isSmoothing()
                || smoothedQ.isSmoothing();
        }
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    /** The parameter children of `state`, without any A/B wrapper it may carry,
        so a snapshot never contains a copy of an older snapshot. */
    static juce::ValueTree extractParameters (const juce::ValueTree& state);

    /** 1, 2 or 4 for a choice parameter value. */
    static int oversamplingFactorFor (float choiceIndex) noexcept;

    // Retunes the bands, the ramps and the reported latency for `factor`. Safe
    // on the audio thread: both oversamplers were prepared up front, so nothing
    // here allocates.
    void applyOversamplingFactor (int factor) noexcept;
    void retuneSmoothing (double processingRate) noexcept;
    /** Reads the parameter and, when it moved, ducks the wet path, switches the
        oversampler and fades back in. Called once per block. */
    void updateOversampling() noexcept;

    void timerCallback() override;

    // Both of these expect abLock to be held.
    void storeActiveAbSnapshot();
    void recallAbSnapshot (int slot);

    /** 1 when the band should be heard, 0 when it is bypassed or muted by a solo. */
    float bandMixTarget (int band) const noexcept;
    void updateFilterCoefficients() noexcept;
    void processChunk (juce::AudioBuffer<float>& buffer, int start, int length, int channelsToProcess);
    void processWet (juce::AudioBuffer<float>& buffer, int start, int length, int channelsToProcess);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* bypassParameter = nullptr;
    std::atomic<int>    soloBand { -1 };

    // The bands run in series: band 0 feeds band 1, and so on.
    std::array<BandState, ParamIDs::numBands> bands;

    // 1 = fully processed, 0 = fully bypassed. Fading between the two instead of
    // switching keeps a bypass click out of the master bus.
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Holds the input while the wet signal is faded in or out. Sized once in
    // prepareToPlay(); processBlock never allocates.
    juce::AudioBuffer<float> dryBuffer;

    waives::spectrum::Analyzer spectrumAnalyzer;

    std::atomic<float>* oversamplingParameter = nullptr;
    std::atomic<int>    activeOversamplingFactor { 1 };
    std::atomic<double> processingSampleRate { 0.0 };

    // True from the moment the factor changed until the switch has been made.
    // While it is set the wet target belongs to the duck, not to the bypass.
    bool switchingOversampling = false;

    // The audio thread stores the latency here; the timer copies it into the
    // host-facing value on the message thread.
    std::atomic<int> reportedLatency { 0 };

    // The wet path is delayed by the resampler, so the dry signal is delayed by
    // the same amount. That keeps the crossfade on one instant of audio and
    // keeps the plugin's delay constant when it is bypassed.
    juce::AudioBuffer<float> dryDelayBuffer;
    int dryDelayWriteIndex = 0;

    // Both are prepared in prepareToPlay(), so changing the factor mid-session
    // only switches which one runs.
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler2x;
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler4x;

    std::atomic<int>    currentProgram { 0 };

    // Guarded by abLock: the editor and the host's state calls both touch them.
    juce::CriticalSection abLock;
    std::array<juce::ValueTree, 2> abSnapshots;
    std::atomic<int>    activeAbSlot { 0 };

    std::atomic<double> currentSampleRate { 0.0 };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<int>    activeChannels    { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMasteringEQAudioProcessor)
};
