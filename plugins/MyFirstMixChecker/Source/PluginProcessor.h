#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "MixCheckerDsp.h"

#include <array>
#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* profile = "profile";
    inline constexpr const char* width   = "width";
    inline constexpr const char* mono    = "mono";
    inline constexpr const char* invert  = "invert";
    inline constexpr const char* trim    = "trim";
    inline constexpr const char* bypass  = "bypass";
}

class MyFirstMixCheckerAudioProcessor final : public juce::AudioProcessor
{
public:
    MyFirstMixCheckerAudioProcessor();
    ~MyFirstMixCheckerAudioProcessor() override;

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
    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* profileParameter = nullptr;
    std::atomic<float>* widthParameter   = nullptr;
    std::atomic<float>* monoParameter    = nullptr;
    std::atomic<float>* invertParameter  = nullptr;
    std::atomic<float>* trimParameter    = nullptr;
    std::atomic<float>* bypassParameter  = nullptr;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedMono;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedGain;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    std::array<waives::mixchecker::Chain, 2> chains;
    std::array<waives::mixchecker::Chain, 2> previousChains;

    // Crossfades the previous speaker filter into the new one so a profile
    // change does not click.
    float profileFade = 1.0f;
    float profileFadeStep = 0.0f;
    int currentProfile = 0;

    std::atomic<double> currentSampleRate { 0.0 };
    long long debugCounter = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstMixCheckerAudioProcessor)
};
