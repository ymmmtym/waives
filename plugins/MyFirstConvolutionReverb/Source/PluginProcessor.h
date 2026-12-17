#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "WaivesDsp.h"

#include <atomic>

// Parameter IDs end up in saved sessions and automation lanes, so they must
// never change once released.
namespace ParamIDs
{
    inline constexpr const char* size     = "size";
    inline constexpr const char* decay    = "decay";
    inline constexpr const char* damping  = "damping";
    inline constexpr const char* predelay = "predelay";
    inline constexpr const char* width    = "width";
    inline constexpr const char* mix      = "mix";
    inline constexpr const char* bypass   = "bypass";
}

class MyFirstConvolutionReverbAudioProcessor final : public juce::AudioProcessor,
                                                     private juce::Timer
{
public:
    MyFirstConvolutionReverbAudioProcessor();
    ~MyFirstConvolutionReverbAudioProcessor() override;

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
    int    getImpulseSize()       const noexcept { return convolution.getCurrentIRSize(); }

    juce::AudioProcessorValueTreeState& getValueTreeState() noexcept { return apvts; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    void processInternal (juce::AudioBuffer<float>& buffer, bool forceBypass);
    void timerCallback() override;

    juce::AudioBuffer<float> buildImpulseResponse() const;
    void regenerateImpulse();

    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* sizeParameter     = nullptr;
    std::atomic<float>* decayParameter    = nullptr;
    std::atomic<float>* dampingParameter  = nullptr;
    std::atomic<float>* predelayParameter = nullptr;
    std::atomic<float>* widthParameter    = nullptr;
    std::atomic<float>* mixParameter      = nullptr;
    std::atomic<float>* bypassParameter   = nullptr;

    // The queue must outlive the convolution engine.
    juce::dsp::ConvolutionMessageQueue messageQueue;
    juce::dsp::Convolution convolution { messageQueue };

    // Sized in prepareToPlay() and reused by every block: processBlock() must
    // not allocate. Two channels even for mono input, so the engine always sees
    // the stereo layout it was prepared with.
    juce::AudioBuffer<float> wetBuffer;

    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWidth;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> smoothedWet;

    // Written by prepareToPlay() and the message-thread timer, never by the
    // audio thread.
    float  lastImpulseSize     = -1.0f;
    float  lastImpulseDecay    = -1.0f;
    float  lastImpulseDamping  = -1.0f;
    float  lastImpulsePredelay = -1.0f;
    double lastImpulseRate     = -1.0;

    std::atomic<bool>   prepared          { false };
    std::atomic<int>    currentBlockSize  { 0 };
    std::atomic<double> currentSampleRate { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MyFirstConvolutionReverbAudioProcessor)
};
