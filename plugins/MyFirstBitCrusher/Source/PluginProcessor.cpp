#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatBits (int bits, int) { return juce::String (bits) + " bit"; }
    juce::String formatFactor (int factor, int) { return juce::String (factor) + "x"; }

    // Tone is a low-pass after the quantiser: at 100 % it is open, so the wet
    // path stays exactly the quantised signal.
    constexpr float openToneAmount = 99.95f;
    constexpr double toneMinimumHz = 500.0;
    constexpr double toneRange = 40.0;   // 500 Hz ... 20 kHz

    // Recomputing the biquad every sample would be wasted work; 32 samples is
    // short enough that a moving tone knob does not zipper.
    constexpr int toneUpdateInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBitCrusherAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamIDs::bits, versionHint }, "Bits", 1, 16, 8,
        juce::AudioParameterIntAttributes().withStringFromValueFunction (formatBits)));

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamIDs::downsample, versionHint }, "Downsample", 1, 64, 1,
        juce::AudioParameterIntAttributes().withStringFromValueFunction (formatFactor)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstBitCrusherAudioProcessor::MyFirstBitCrusherAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    bitsParameter       = apvts.getRawParameterValue (ParamIDs::bits);
    downsampleParameter = apvts.getRawParameterValue (ParamIDs::downsample);
    driveParameter      = apvts.getRawParameterValue (ParamIDs::drive);
    toneParameter       = apvts.getRawParameterValue (ParamIDs::tone);
    outputParameter     = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter        = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstBitCrusherAudioProcessor::~MyFirstBitCrusherAudioProcessor() = default;

//==============================================================================
void MyFirstBitCrusherAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDrive.reset (sampleRate, rampSeconds);
    smoothedOutput.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);

    smoothedDrive.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedOutput.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedTone.setCurrentAndTargetValue (toneParameter->load());
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& filter : toneFilters)
    {
        filter.setCoefficients (waives::dsp::identity());
        filter.reset();
    }

    heldSamples.fill (0.0f);
    holdCounter = 0;
    toneUpdateCountdown = 0;
}

void MyFirstBitCrusherAudioProcessor::releaseResources()
{
}

bool MyFirstBitCrusherAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstBitCrusherAudioProcessor::updateToneCoefficients (float toneAmount, double sampleRate)
{
    if (toneAmount >= openToneAmount)
    {
        const auto open = waives::dsp::identity();

        for (auto& filter : toneFilters)
        {
            filter.setCoefficients (open);
            filter.reset();
        }

        return;
    }

    const auto cutoff = toneMinimumHz * std::pow (toneRange, (double) toneAmount / 100.0);
    const auto coefficients = waives::dsp::lowPass (sampleRate, cutoff, 0.70710678);

    for (auto& filter : toneFilters)
        filter.setCoefficients (coefficients);
}

//==============================================================================
void MyFirstBitCrusherAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstBitCrusherAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstBitCrusherAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), 2);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bits   = juce::jlimit (1, 16, (int) bitsParameter->load());
    const auto factor = juce::jlimit (1, 64, (int) downsampleParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedDrive.setTargetValue (juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedTone.setTargetValue (toneParameter->load());

    // Mid-tread quantiser: 2^bits steps span [-1, 1], with 0 as a level.
    const auto step = 2.0f / (float) (1 << bits);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto driveGain = smoothedDrive.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();
        const auto wet = smoothedWet.getNextValue();
        const auto toneAmount = smoothedTone.getNextValue();

        if (toneUpdateCountdown <= 0)
        {
            updateToneCoefficients (toneAmount, sampleRate);
            toneUpdateCountdown = toneUpdateInterval;
        }

        --toneUpdateCountdown;

        if (holdCounter == 0)
        {
            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto driven = buffer.getSample (channel, sample) * driveGain;
                const auto quantised = std::round (driven / step) * step;
                heldSamples[(size_t) channel] = juce::jlimit (-1.0f, 1.0f, quantised);
            }
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto crushed = toneFilters[(size_t) channel].processSample (heldSamples[(size_t) channel]);
            const auto output = crushed * outputGain * wet + dry * (1.0f - wet);

            buffer.setSample (channel, sample, output);
        }

        if (++holdCounter >= factor)
            holdCounter = 0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBitCrusherAudioProcessor::createEditor()
{
    return new MyFirstBitCrusherAudioProcessorEditor (*this);
}

bool MyFirstBitCrusherAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBitCrusherAudioProcessor::getName() const
{
    return "MyFirstBitCrusher";
}

bool MyFirstBitCrusherAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBitCrusherAudioProcessor::producesMidi() const { return false; }
bool MyFirstBitCrusherAudioProcessor::isMidiEffect() const { return false; }
double MyFirstBitCrusherAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstBitCrusherAudioProcessor::getNumPrograms() { return 1; }
int MyFirstBitCrusherAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstBitCrusherAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstBitCrusherAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstBitCrusherAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstBitCrusherAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBitCrusherAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBitCrusherAudioProcessor();
}
