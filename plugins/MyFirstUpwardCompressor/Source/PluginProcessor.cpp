#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int decimals)
    {
        return juce::String (db, decimals) + " dB";
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 1 : 0) + " ms";
    }

    juce::String formatRatio (float ratio, int)
    {
        if (ratio <= 1.0001f)
            return "1.0 : 1 (off)";

        return juce::String (ratio, 1) + " : 1";
    }

    constexpr double rampSeconds = 0.02;

    // Upward compression would otherwise chase the noise floor all the way up:
    // a -120 dB floor at 10:1 is more than 80 dB of gain. The ceiling keeps the
    // plugin usable with real material.
    constexpr float maxBoostDb = 40.0f;

    // Smooths the computed gain so moving the threshold or ratio does not step.
    constexpr float gainSmoothingSeconds = 0.002f;

    constexpr float silenceFloor = 1.0e-6f;   // -120 dBFS
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstUpwardCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        juce::NormalisableRange<float> { 1.0f, 200.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        juce::NormalisableRange<float> { 20.0f, 1000.0f, 1.0f }, 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([](float percent, int)
                                          {
                                              return juce::String (percent, 1) + " %";
                                          })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstUpwardCompressorAudioProcessor::MyFirstUpwardCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstUpwardCompressorAudioProcessor::~MyFirstUpwardCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstUpwardCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    envelope = 0.0f;
    gainDb   = 0.0f;
    currentGainDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstUpwardCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstUpwardCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstUpwardCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstUpwardCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstUpwardCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    const auto threshold = thresholdParameter->load();
    const auto ratio     = std::max (1.0f, ratioParameter->load());
    const auto slope     = 1.0f - 1.0f / ratio;

    const auto attackSeconds  = std::max (0.001f, attackParameter->load() * 0.001f);
    const auto releaseSeconds = std::max (0.02f, releaseParameter->load() * 0.001f);
    const auto attackCoefficient  = 1.0f - (float) std::exp (-1.0 / ((double) attackSeconds * sampleRate));
    const auto releaseCoefficient = 1.0f - (float) std::exp (-1.0 / ((double) releaseSeconds * sampleRate));
    const auto gainCoefficient    = 1.0f - (float) std::exp (-1.0 / ((double) gainSmoothingSeconds * sampleRate));

    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // One detector for all channels keeps the stereo image intact: a loud
        // left channel must not be lifted differently from a quiet right one.
        float peak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, sample)));

        const auto coefficient = peak > envelope ? attackCoefficient : releaseCoefficient;
        envelope += (peak - envelope) * coefficient;

        const auto levelDb = 20.0f * std::log10 (juce::jmax (envelope, silenceFloor));

        auto targetGainDb = 0.0f;

        if (levelDb < threshold)
            targetGainDb = std::min ((threshold - levelDb) * slope, maxBoostDb);

        gainDb += (targetGainDb - gainDb) * gainCoefficient;

        const auto gain       = std::pow (10.0f, gainDb * 0.05f);
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = dry * gain * outputGain;
            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));
        }
    }

    currentGainDb.store (gainDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstUpwardCompressorAudioProcessor::createEditor()
{
    return new MyFirstUpwardCompressorAudioProcessorEditor (*this);
}

bool MyFirstUpwardCompressorAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstUpwardCompressorAudioProcessor::getName() const
{
    return "MyFirstUpwardCompressor";
}

bool MyFirstUpwardCompressorAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstUpwardCompressorAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstUpwardCompressorAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstUpwardCompressorAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstUpwardCompressorAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstUpwardCompressorAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstUpwardCompressorAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstUpwardCompressorAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstUpwardCompressorAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstUpwardCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstUpwardCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstUpwardCompressorAudioProcessor();
}
