#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaivesDsp.h"

#include <cmath>

namespace
{
    // A range whose 0..1 midpoint lands on `centre`, i.e. a log-style control.
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatSignedPercent (float percent, int)
    {
        return (percent > 0.0f ? "+" : "") + juce::String (percent, 1) + " %";
    }

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding, not before: 999.99 ms would print as
        // "1000.0 ms", which parses back as 1000 ms and prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    // Keeps the ratio finite at silence without letting it reach 1/0.
    constexpr float envelopeFloor = 1.0e-6f;

    // +/- 24 dB is as far as a shaper should ever go; beyond that a transient
    // would just be clipped by the host anyway.
    constexpr float minimumGain = 1.0f / 16.0f;
    constexpr float maximumGain = 16.0f;

    float followEnvelope (float envelope, float target, float attackCoefficient,
                          float releaseCoefficient) noexcept
    {
        const auto coefficient = target > envelope ? attackCoefficient : releaseCoefficient;
        return coefficient * envelope + (1.0f - coefficient) * target;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTransientShaperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatSignedPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sustain, versionHint }, "Sustain",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatSignedPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        makeLogRange (0.5f, 20.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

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

MyFirstTransientShaperAudioProcessor::MyFirstTransientShaperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    attackParameter  = apvts.getRawParameterValue (ParamIDs::attack);
    sustainParameter = apvts.getRawParameterValue (ParamIDs::sustain);
    speedParameter   = apvts.getRawParameterValue (ParamIDs::speed);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTransientShaperAudioProcessor::~MyFirstTransientShaperAudioProcessor() = default;

//==============================================================================
void MyFirstTransientShaperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedShaping.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedShaping.setCurrentAndTargetValue (attackParameter->load() * 0.01f
                                              - sustainParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full output gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    fastEnvelope = 0.0f;
    slowEnvelope = 0.0f;
    peakShapingDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstTransientShaperAudioProcessor::releaseResources()
{
}

bool MyFirstTransientShaperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTransientShaperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTransientShaperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                            bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto attackAmount  = juce::jlimit (-1.0f, 1.0f, attackParameter->load() * 0.01f);
    const auto sustainAmount = juce::jlimit (-1.0f, 1.0f, sustainParameter->load() * 0.01f);
    const auto speedSeconds  = juce::jmax (0.0005f, speedParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    // Positive exponent boosts whatever the fast envelope sees that the slow one
    // does not (the attack); a negative one boosts the tail the slow envelope
    // still remembers after the fast one has fallen. Attack and sustain move the
    // same exponent in opposite directions, so they cancel rather than fight.
    smoothedShaping.setTargetValue (attackAmount - sustainAmount);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // Recalculated once per block, never per sample.
    const auto fastAttackCoefficient  = (float) std::exp (-1.0 / (speedSeconds * sampleRate));
    const auto fastReleaseCoefficient = (float) std::exp (-1.0 / (juce::jmax (0.02f, speedSeconds * 8.0f) * sampleRate));
    const auto slowAttackCoefficient  = (float) std::exp (-1.0 / (juce::jmax (0.02f, speedSeconds * 16.0f) * sampleRate));
    const auto slowReleaseCoefficient = (float) std::exp (-1.0 / (0.4 * sampleRate));

    float shapingPeakDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        fastEnvelope = followEnvelope (fastEnvelope, detector,
                                       fastAttackCoefficient, fastReleaseCoefficient);
        slowEnvelope = followEnvelope (slowEnvelope, detector,
                                       slowAttackCoefficient, slowReleaseCoefficient);

        const auto exponent = smoothedShaping.getNextValue();

        auto shapingGain = 1.0f;

        if (exponent > 0.0f || exponent < 0.0f)
        {
            const auto ratio = (fastEnvelope + envelopeFloor) / (slowEnvelope + envelopeFloor);
            shapingGain = juce::jlimit (minimumGain, maximumGain, std::pow (ratio, exponent));
        }

        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // The shaper reports no latency, so the dry side is sample-aligned and
        // mix / bypass need no delay line.
        const auto gain = shapingGain * outputGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        shapingPeakDb = juce::jmax (shapingPeakDb,
                                   std::abs (juce::Decibels::gainToDecibels (shapingGain)));
    }

    waives::dsp::updatePeak (peakShapingDb, shapingPeakDb);
}

float MyFirstTransientShaperAudioProcessor::getPeakShapingDb() const noexcept
{
    return peakShapingDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTransientShaperAudioProcessor::createEditor()
{
    return new MyFirstTransientShaperAudioProcessorEditor (*this);
}

bool MyFirstTransientShaperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTransientShaperAudioProcessor::getName() const
{
    return "MyFirstTransientShaper";
}

bool MyFirstTransientShaperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTransientShaperAudioProcessor::producesMidi() const { return false; }
bool MyFirstTransientShaperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTransientShaperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTransientShaperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTransientShaperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTransientShaperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTransientShaperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTransientShaperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTransientShaperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTransientShaperAudioProcessor();
}
