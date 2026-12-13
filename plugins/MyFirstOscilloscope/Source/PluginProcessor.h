#pragma once

#include "Oscilloscope.h"

#include <juce_audio_processors/juce_audio_processors.h>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* timebase = "timebase";
    inline constexpr const char* trigger  = "trigger";
    inline constexpr const char* channel  = "channel";
}

/** Stereo oscilloscope: audio passes through bit-exact while the processor
    keeps a lock-free history of the last samples for the editor to draw. */
class MyFirstOscilloscopeAudioProcessor final : public juce::AudioProcessor
{
public:
    enum class ChannelMode
    {
        stereo = 0,
        left,
        right,
        mid
    };

    MyFirstOscilloscopeAudioProcessor();
    ~MyFirstOscilloscopeAudioProcessor() override;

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
    /** Message thread. Pulls the window selected by the timebase parameter. */
    int updateDisplay() noexcept;

    /** Message thread. Pulls an explicit window, used by the headless tests. */
    int pullDisplay (int numFrames, float triggerLevel) noexcept;

    const waives::scope::Scope& getScope() const noexcept { return scope; }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void capture (const juce::AudioBuffer<float>& buffer) noexcept;

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* timebaseParameter = nullptr;
    std::atomic<float>* triggerParameter  = nullptr;

    waives::scope::Scope scope;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstOscilloscopeAudioProcessor)
};
