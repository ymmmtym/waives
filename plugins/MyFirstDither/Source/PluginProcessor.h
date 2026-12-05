#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>

#include "WaivesDsp.h"

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* bitDepth = "bitDepth";
    inline constexpr const char* mode     = "mode";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstDitherAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstDitherAudioProcessor();
    ~MyFirstDitherAudioProcessor() override;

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
    int getBitDepth() const noexcept;

    /** LSB size of the selected depth as a positive dBFS level (e.g. 96.3 for
        16 bit), i.e. the floor the dither is working against. */
    float getQuantisationStepDb() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void resetQuantiserState() noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* bitDepthParameter = nullptr;
    std::atomic<float>* modeParameter     = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // Error feedback for the shaped mode. One entry per channel so the shaping
    // of one side never modulates the other.
    std::array<float, 2> error1 {};
    std::array<float, 2> error2 {};

    // Independent generators per channel: identical noise on both sides would
    // collapse to mono in a correlated way and sound like a tone.
    std::array<waives::dsp::Noise, 2> noise;

    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstDitherAudioProcessor)
};
