#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaivesDsp.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 1) + " dB"; }

    // Detector time constants. The fast pair reacts to the leading edge of a
    // note, the slow pair tracks the body; their difference is what separates
    // an attack from a sustain.
    constexpr double fastAttackMilliseconds  = 0.5;
    constexpr double fastReleaseMilliseconds = 60.0;
    constexpr double slowAttackMilliseconds  = 40.0;
    constexpr double slowReleaseMilliseconds = 250.0;

    // Below this the two envelopes are too close to divide safely, so a hit is
    // treated as pure transient.
    constexpr float envelopeFloor = 1.0e-6f;

    constexpr float minimumGain = 0.0f;
    constexpr float maximumGain = 4.0f;

    float coefficientFor (double milliseconds, double sampleRate) noexcept
    {
        return (float) std::exp (-1.0 / (milliseconds * 0.001 * sampleRate));
    }

    struct FactoryPreset
    {
        const char* name;
        float attackPercent;
        float sustainPercent;
        float mixPercent;
        float outputDb;
    };

    constexpr FactoryPreset factoryPresets[] = {
        { "Default",  0.0f,   0.0f, 100.0f, 0.0f },
        { "Punch",   70.0f, -30.0f, 100.0f, 0.0f },
        { "Snappy",  90.0f, -70.0f, 100.0f, 1.0f },
        { "Body",     0.0f,  60.0f, 100.0f, -1.0f },
        { "Parallel", 50.0f, -40.0f,  50.0f, 0.0f },
    };

    constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));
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
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sustain, versionHint }, "Sustain",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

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
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTransientShaperAudioProcessor::~MyFirstTransientShaperAudioProcessor() = default;

//==============================================================================
void MyFirstTransientShaperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    const auto rate = sampleRate > 0.0 ? sampleRate : 44100.0;

    fastAttackCoefficient  = coefficientFor (fastAttackMilliseconds, rate);
    fastReleaseCoefficient = coefficientFor (fastReleaseMilliseconds, rate);
    slowAttackCoefficient  = coefficientFor (slowAttackMilliseconds, rate);
    slowReleaseCoefficient = coefficientFor (slowReleaseMilliseconds, rate);

    fastEnvelope.reset();
    slowEnvelope.reset();

    // 20 ms is the repository's standard for parameter smoothing, so a knob move
    // is a ramp rather than a step.
    smoothedAttack.reset (rate, 0.02);
    smoothedSustain.reset (rate, 0.02);
    smoothedMix.reset (rate, 0.02);
    smoothedOutputGain.reset (rate, 0.02);
    smoothedWet.reset (rate, 0.02);

    smoothedAttack.setCurrentAndTargetValue (attackParameter->load() * 0.01f);
    smoothedSustain.setCurrentAndTargetValue (sustainParameter->load() * 0.01f);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    for (auto& meter : meterLevels)
        meter.store (0.0f, std::memory_order_relaxed);

    currentSampleRate.store (rate, std::memory_order_relaxed);
}

void MyFirstTransientShaperAudioProcessor::releaseResources() {}

bool MyFirstTransientShaperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainInput  = layouts.getMainInputChannelSet();
    const auto& mainOutput = layouts.getMainOutputChannelSet();

    if (mainInput.isDisabled() || mainOutput.isDisabled())
        return false;

    // Mono in / mono out and stereo in / stereo out are what a shaper is for;
    // anything else would need a per-channel detector choice.
    if (mainInput != mainOutput)
        return false;

    return mainInput == juce::AudioChannelSet::mono()
        || mainInput == juce::AudioChannelSet::stereo();
}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    // The plugin reports no latency, but fading to the dry signal (instead of a
    // hard switch) keeps a bypass from clicking.
    hostBypassRequested.store (true, std::memory_order_relaxed);
    processBlock (buffer, midiMessages);
    hostBypassRequested.store (false, std::memory_order_relaxed);
}

void MyFirstTransientShaperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (getTotalNumOutputChannels(), buffer.getNumChannels());

    for (int channel = getTotalNumInputChannels(); channel < numChannels; ++channel)
        buffer.clear (channel, 0, numSamples);

    if (numChannels <= 0 || numSamples <= 0)
        return;

    smoothedAttack.setTargetValue (attackParameter->load() * 0.01f);
    smoothedSustain.setTargetValue (sustainParameter->load() * 0.01f);
    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    const bool bypassed = hostBypassRequested.load (std::memory_order_relaxed)
                       || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // The detector listens to the loudest channel so a transient on one side
    // shapes both sides equally.
    const int detectorChannels = juce::jmin (numChannels, 2);

    for (int i = 0; i < numSamples; ++i)
    {
        float rectified = 0.0f;

        for (int channel = 0; channel < detectorChannels; ++channel)
            rectified = juce::jmax (rectified, std::abs (buffer.getSample (channel, i)));

        const auto fast = fastEnvelope.follow (rectified, fastAttackCoefficient,
                                               fastReleaseCoefficient);
        const auto slow = slowEnvelope.follow (rectified, slowAttackCoefficient,
                                               slowReleaseCoefficient);

        // How much of the signal is transient (fast above slow) versus decaying
        // body (fast below slow), normalised to [-1, 1].
        const auto reference = juce::jmax (slow, envelopeFloor);
        const auto delta = juce::jlimit (-1.0f, 1.0f, (fast - slow) / reference);

        const auto attackAmount  = smoothedAttack.getNextValue();
        const auto sustainAmount = smoothedSustain.getNextValue();
        const auto mix           = smoothedMix.getNextValue();
        const auto wet           = smoothedWet.getNextValue();
        const auto outputGain    = smoothedOutputGain.getNextValue();

        // Positive sustain lifts the body, negative shortens the tail.
        const auto shapedGain = 1.0f + attackAmount  * juce::jmax (delta, 0.0f)
                                     + sustainAmount * juce::jmax (-delta, 0.0f);

        const auto gain = juce::jlimit (minimumGain, maximumGain, shapedGain) * outputGain;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, i);
            const auto wetSignal = dry * gain;
            const auto mixed = dry + (wetSignal - dry) * mix;
            const auto output = dry + (mixed - dry) * wet;

            buffer.setSample (channel, i, output);

            if (channel < 2)
                waives::dsp::updatePeak (meterLevels[(size_t) channel], std::abs (output));
        }
    }

    activeChannels.store (numChannels, std::memory_order_relaxed);
    currentBlockSize.store (numSamples, std::memory_order_relaxed);
}

float MyFirstTransientShaperAudioProcessor::getMeterLevel (int channel) const noexcept
{
    if (! juce::isPositiveAndBelow (channel, (int) meterLevels.size()))
        return 0.0f;

    return meterLevels[(size_t) channel].exchange (0.0f, std::memory_order_relaxed);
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
int MyFirstTransientShaperAudioProcessor::getNumPrograms() { return numFactoryPresets; }

int MyFirstTransientShaperAudioProcessor::getCurrentProgram()
{
    return currentProgram.load (std::memory_order_relaxed);
}

void MyFirstTransientShaperAudioProcessor::setCurrentProgram (int index)
{
    applyFactoryPreset (index);
}

void MyFirstTransientShaperAudioProcessor::applyFactoryPreset (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return;

    const auto& preset = factoryPresets[index];

    const auto apply = [this] (const char* parameterID, float realValue)
    {
        auto* parameter = apvts.getParameter (parameterID);

        jassert (parameter != nullptr);

        if (parameter != nullptr)
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    };

    apply (ParamIDs::attack,  preset.attackPercent);
    apply (ParamIDs::sustain, preset.sustainPercent);
    apply (ParamIDs::mix,     preset.mixPercent);
    apply (ParamIDs::output,  preset.outputDb);

    currentProgram.store (index, std::memory_order_relaxed);
}

const juce::String MyFirstTransientShaperAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void MyFirstTransientShaperAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("programIndex", getCurrentProgram(), nullptr);

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTransientShaperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    apvts.replaceState (juce::ValueTree::fromXml (*xml));

    const auto index = (int) apvts.state.getProperty ("programIndex", 0);
    currentProgram.store (juce::jlimit (0, numFactoryPresets - 1, index), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTransientShaperAudioProcessor();
}
