#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr double minimumStopMs = 50.0;
    constexpr double maximumStopMs = 4000.0;

    // The read head falls behind the write head by at most 3/4 of the ramp
    // time (curve exponent 3), so 4.2 s covers the longest stop.
    constexpr double bufferSeconds = 4.2;

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // Test "ms" before "s": every "800 ms" also ends in an s, and the
        // seconds branch would otherwise turn it into 800 s.
        return juce::String (milliseconds, 0) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTapeStopAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::stop, versionHint }, "Stop", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        juce::NormalisableRange<float> { (float) minimumStopMs, (float) maximumStopMs, 1.0f },
        800.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::curve, versionHint }, "Curve",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTapeStopAudioProcessor::MyFirstTapeStopAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    stopParameter   = apvts.getRawParameterValue (ParamIDs::stop);
    timeParameter   = apvts.getRawParameterValue (ParamIDs::time);
    curveParameter  = apvts.getRawParameterValue (ParamIDs::curve);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTapeStopAudioProcessor::~MyFirstTapeStopAudioProcessor() = default;

//==============================================================================
void MyFirstTapeStopAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (bufferSeconds * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    smoothedOutputGain.reset (sampleRate, 0.02);
    smoothedEffectMix.reset (sampleRate, 0.01);

    smoothedOutputGain.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                                     ? 1.0f
                                                     : juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedEffectMix.setCurrentAndTargetValue (0.0f);

    stopProgress = 0.0;
    readDelaySamples = 1.0;
    tapeActive = false;
    finishing = false;
}

void MyFirstTapeStopAudioProcessor::releaseResources()
{
}

bool MyFirstTapeStopAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTapeStopAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTapeStopAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTapeStopAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto stopRequested = ! bypassed && stopParameter->load() > 0.5f;

    const auto stopSeconds = juce::jlimit (minimumStopMs * 0.001, maximumStopMs * 0.001,
                                           (double) timeParameter->load() * 0.001);
    const auto progressIncrement = 1.0 / (stopSeconds * sampleRate);

    // 0 % is a linear ramp, 100 % an aggressive one that drops the pitch early.
    const auto curveExponent = 0.5 + (double) curveParameter->load() * 0.025;

    smoothedOutputGain.setTargetValue (bypassed
                                           ? 1.0f
                                           : juce::Decibels::decibelsToGain (outputParameter->load()));

    if (stopRequested && ! tapeActive)
    {
        tapeActive = true;
        finishing = false;
        stopProgress = 0.0;
        readDelaySamples = 1.0;
    }

    if (stopRequested)
    {
        finishing = false;
        smoothedEffectMix.setTargetValue (1.0f);
    }
    else if (tapeActive && ! finishing && (bypassed || stopProgress <= 0.0))
    {
        // Bypass must fade out at once, not wait for a spin-up that may still
        // have seconds to run.
        finishing = true;
        smoothedEffectMix.setTargetValue (0.0f);
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedEffectMix.getNextValue();
        const auto gain = smoothedOutputGain.getNextValue();

        auto speed = 1.0f;
        auto advanceLine = true;

        if (tapeActive)
        {
            if (stopRequested)
            {
                stopProgress = juce::jmin (1.0, stopProgress + progressIncrement);
            }
            else if (! finishing)
            {
                stopProgress = juce::jmax (0.0, stopProgress - progressIncrement);

                if (stopProgress <= 0.0)
                {
                    finishing = true;
                    smoothedEffectMix.setTargetValue (0.0f);
                }
            }

            speed = (float) std::pow (1.0 - stopProgress, curveExponent);
            advanceLine = speed > 0.0f;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            // Once the tape has stopped (speed 0) the output is silence, not
            // the dry input: a stopped tape does not pass the signal through.
            const auto tape = ! tapeActive
                                  ? dry
                                  : (advanceLine ? delayLine.read (channel, (float) readDelaySamples) * speed
                                                 : 0.0f);

            if (advanceLine)
                delayLine.write (channel, dry);

            buffer.setSample (channel, sample, (dry + (tape - dry) * mix) * gain);
        }

        if (advanceLine)
        {
            if (tapeActive && speed > 0.0f)
                readDelaySamples = juce::jmin (readDelaySamples + 1.0 - (double) speed,
                                               (double) delayLine.getCapacity() - 2.0);

            delayLine.advance();
        }
    }

    if (finishing && ! smoothedEffectMix.isSmoothing())
    {
        tapeActive = false;
        finishing = false;
        stopProgress = 0.0;
        readDelaySamples = 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTapeStopAudioProcessor::createEditor()
{
    return new MyFirstTapeStopAudioProcessorEditor (*this);
}

bool MyFirstTapeStopAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTapeStopAudioProcessor::getName() const
{
    return "MyFirstTapeStop";
}

bool MyFirstTapeStopAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTapeStopAudioProcessor::producesMidi() const { return false; }
bool MyFirstTapeStopAudioProcessor::isMidiEffect() const { return false; }

// The longest stop plays material from up to four seconds back.
double MyFirstTapeStopAudioProcessor::getTailLengthSeconds() const { return 4.0; }

//==============================================================================
int MyFirstTapeStopAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTapeStopAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTapeStopAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTapeStopAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTapeStopAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTapeStopAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTapeStopAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTapeStopAudioProcessor();
}
