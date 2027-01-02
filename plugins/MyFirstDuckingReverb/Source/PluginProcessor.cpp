#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Every custom display format needs a parser that accepts it back, or the
    // CLAP param-conversion check reads the label instead of the number.
    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatSeconds (float seconds, int) { return juce::String (seconds, 2) + " s"; }
    juce::String formatHertz (float hertz, int)     { return juce::String (juce::roundToInt (hertz)) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (juce::roundToInt (ms)) + " ms"; }

    // "ms" has to be tested before "s": every millisecond label also ends in s.
    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    // One-pole lowpass coefficient that puts the comb loop's -3 dB point at the
    // requested tone frequency.
    float dampingForTone (float hertz, double sampleRate) noexcept
    {
        if (sampleRate <= 0.0)
            return 0.5f;

        return (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                        * (double) hertz / sampleRate));
    }

    // Ducking is linear between these two input levels: below the threshold the
    // wet path is untouched, at the knee it is fully ducked.
    constexpr float duckThreshold = 0.01f;
    constexpr float duckKnee      = 0.25f;

    constexpr double followerAttackSeconds = 0.002;
    constexpr double duckSmoothingSeconds  = 0.010;
    constexpr double rampSeconds           = 0.020;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDuckingReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Size",
        makeLogRange (0.3f, 12.0f, 2.0f), 2.5f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        makeLogRange (800.0f, 16000.0f, 4000.0f), 6000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::duck, versionHint }, "Duck",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 1000.0f, 200.0f), 180.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDuckingReverbAudioProcessor::MyFirstDuckingReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sizeParameter    = apvts.getRawParameterValue (ParamIDs::size);
    toneParameter    = apvts.getRawParameterValue (ParamIDs::tone);
    duckParameter    = apvts.getRawParameterValue (ParamIDs::duck);
    releaseParameter = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDuckingReverbAudioProcessor::~MyFirstDuckingReverbAudioProcessor() = default;

//==============================================================================
void MyFirstDuckingReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    reverb.prepare (sampleRate, juce::jmax (1, getTotalNumOutputChannels()));
    reverb.reset();
    reverb.setDecay (sizeParameter->load(), dampingForTone (toneParameter->load(), sampleRate));

    follower.prepare (sampleRate, followerAttackSeconds, releaseParameter->load() * 0.001);
    follower.reset();

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedDuck.reset (sampleRate, duckSmoothingSeconds);

    // Start settled: a session that opens at 0 % mix must not fade in, and a
    // bypassed session must not ramp the tail down from full.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedDuck.setCurrentAndTargetValue (1.0f);

    duckGainMeter.store (1.0f, std::memory_order_relaxed);
}

void MyFirstDuckingReverbAudioProcessor::releaseResources()
{
}

bool MyFirstDuckingReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDuckingReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDuckingReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    // The reverb adds no latency, so the bypassed path is the input untouched.
    processInternal (buffer, true);
}

void MyFirstDuckingReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    if (forceBypass || bypassParameter->load() > 0.5f)
    {
        // Nothing to cross-fade: the dry path is the input, and freezing the
        // reverb keeps its tail from changing shape while bypassed.
        smoothedWet.setTargetValue (0.0f);
        smoothedWet.setCurrentAndTargetValue (0.0f);
        duckGainMeter.store (1.0f, std::memory_order_relaxed);
        return;
    }

    reverb.setDecay (sizeParameter->load(), dampingForTone (toneParameter->load(), sampleRate));
    follower.setReleaseSeconds (releaseParameter->load() * 0.001, sampleRate);

    smoothedWet.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto duckAmount = juce::jlimit (0.0f, 1.0f, duckParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        auto peak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, sample)));

        const auto level = follower.processSample (peak);
        const auto over = juce::jlimit (0.0f, 1.0f, (level - duckThreshold) / (duckKnee - duckThreshold));

        smoothedDuck.setTargetValue (1.0f - duckAmount * over);

        const auto duck = smoothedDuck.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = reverb.processSample (channel, dry);

            // Output trims the effect only: a settled 0 % mix has to return the
            // input unchanged whatever Output says.
            buffer.setSample (channel, sample, dry * (1.0f - wet) + wetSample * wet * duck * outputGain);
        }
    }

    duckGainMeter.store (smoothedDuck.getCurrentValue(), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDuckingReverbAudioProcessor::createEditor()
{
    return new MyFirstDuckingReverbAudioProcessorEditor (*this);
}

bool MyFirstDuckingReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDuckingReverbAudioProcessor::getName() const
{
    return "MyFirstDuckingReverb";
}

bool MyFirstDuckingReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDuckingReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstDuckingReverbAudioProcessor::isMidiEffect() const { return false; }

// The tail outlives the input by one full Size; the host needs the worst case.
double MyFirstDuckingReverbAudioProcessor::getTailLengthSeconds() const { return 12.0; }

//==============================================================================
int MyFirstDuckingReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDuckingReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDuckingReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDuckingReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDuckingReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDuckingReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDuckingReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDuckingReverbAudioProcessor();
}
