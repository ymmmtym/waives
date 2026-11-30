#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaivesDsp.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minimum, float maximum, float centre)
    {
        juce::NormalisableRange<float> range (minimum, maximum);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts and the CLAP validator require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int)  { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, ms < 10.0f ? 1 : 0) + " ms"; }
    juce::String formatRatio (float ratio, int)  { return juce::String (ratio, 1) + " : 1"; }

    constexpr double smoothingSeconds = 0.02;
    constexpr float  meterFloorDb = -60.0f;

    struct FactoryPreset
    {
        const char* name;
        float thresholdDb;
        float ratio;
        float attackMs;
        float releaseMs;
        float kneeDb;
        float makeupDb;
        float mixPercent;
    };

    constexpr FactoryPreset factoryPresets[] = {
        { "Default",       -18.0f,  4.0f,  10.0f, 100.0f, 6.0f,  0.0f, 100.0f },
        { "Drum bus",      -16.0f,  4.0f,   5.0f,  80.0f, 3.0f,  3.0f, 100.0f },
        { "Vocal leveler", -24.0f,  3.0f,   8.0f, 250.0f, 8.0f,  6.0f, 100.0f },
        { "Mix bus glue",  -14.0f,  2.0f,  30.0f, 300.0f, 6.0f,  2.0f, 100.0f },
        { "Fast limiter",   -6.0f, 20.0f,   0.3f,  60.0f, 0.0f,  0.0f, 100.0f },
    };

    constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto addFloat = [&layout] (const char* id, const char* name,
                                     juce::NormalisableRange<float> range, float defaultValue,
                                     const juce::String& label,
                                     juce::String (*formatter) (float, int))
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name, range, defaultValue,
            juce::AudioParameterFloatAttributes().withLabel (label)
                .withStringFromValueFunction (formatter)));
    };

    addFloat (ParamIDs::threshold, "Threshold",
              juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f, "dB", formatDecibels);
    addFloat (ParamIDs::ratio, "Ratio", makeLogRange (1.0f, 20.0f, 4.0f), 4.0f, ": 1", formatRatio);
    addFloat (ParamIDs::attack, "Attack", makeLogRange (0.1f, 100.0f, 10.0f), 10.0f, "ms",
              formatMilliseconds);
    addFloat (ParamIDs::release, "Release", makeLogRange (10.0f, 1000.0f, 100.0f), 100.0f, "ms",
              formatMilliseconds);
    addFloat (ParamIDs::knee, "Knee",
              juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f, "dB", formatDecibels);
    addFloat (ParamIDs::makeup, "Makeup",
              juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f, "dB", formatDecibels);
    addFloat (ParamIDs::mix, "Mix",
              juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f, "%", formatPercent);

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

//==============================================================================
MyFirstCompressorAudioProcessor::MyFirstCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    makeupParameter    = apvts.getRawParameterValue (ParamIDs::makeup);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCompressorAudioProcessor::~MyFirstCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    attackCoefficient  = waives::compressor::timeCoefficient (attackParameter->load(), sampleRate);
    releaseCoefficient = waives::compressor::timeCoefficient (releaseParameter->load(), sampleRate);

    envelope = 0.0f;

    // Start the smoothers on the current values: a fresh instance must not ramp
    // in from the defaults on the first block.
    const auto reset = [sampleRate] (juce::SmoothedValue<float>& value, float target)
    {
        value.reset (sampleRate, smoothingSeconds);
        value.setCurrentAndTargetValue (target);
    };

    reset (smoothedThreshold, thresholdParameter->load());
    reset (smoothedRatio, ratioParameter->load());
    reset (smoothedKnee, kneeParameter->load());
    reset (smoothedMakeupGain, juce::Decibels::decibelsToGain (makeupParameter->load()));
    reset (smoothedMix, mixParameter->load() * 0.01f);
    reset (smoothedWet, bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    gainReductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    if (input != output)
        return false;

    return input == juce::AudioChannelSet::mono()
        || input == juce::AudioChannelSet::stereo();
}

//==============================================================================
void MyFirstCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (buffer.getNumChannels(), 2);

    for (int channel = getTotalNumInputChannels(); channel < buffer.getNumChannels(); ++channel)
        buffer.clear (channel, 0, numSamples);

    smoothedThreshold.setTargetValue (thresholdParameter->load());
    smoothedRatio.setTargetValue (ratioParameter->load());
    smoothedKnee.setTargetValue (kneeParameter->load());
    smoothedMakeupGain.setTargetValue (juce::Decibels::decibelsToGain (makeupParameter->load()));
    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);

    const auto sampleRate = currentSampleRate.load();
    attackCoefficient  = waives::compressor::timeCoefficient (attackParameter->load(), sampleRate);
    releaseCoefficient = waives::compressor::timeCoefficient (releaseParameter->load(), sampleRate);

    const bool bypassed = bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    float blockReduction = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto thresholdDb = smoothedThreshold.getNextValue();
        const auto ratio = smoothedRatio.getNextValue();
        const auto kneeDb = smoothedKnee.getNextValue();
        const auto makeupGain = smoothedMakeupGain.getNextValue();
        const auto mix = smoothedMix.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // A stereo-linked detector: both channels get the same gain, so the
        // stereo image does not wander while the compressor works.
        float peak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        const auto coefficient = peak > envelope ? attackCoefficient : releaseCoefficient;
        envelope = peak + coefficient * (envelope - peak);

        const auto levelDb = juce::Decibels::gainToDecibels (envelope, -120.0f);
        const auto changeDb = waives::compressor::gainChangeDb (levelDb, thresholdDb, ratio, kneeDb);
        const auto gain = juce::Decibels::decibelsToGain (changeDb) * makeupGain;

        blockReduction = juce::jmax (blockReduction, -changeDb);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, i);
            const auto compressed = dry * gain;

            // Mix first, then the bypass crossfade: the dry side of both is the
            // untouched input, and the plugin reports zero latency.
            const auto mixed = dry + (compressed - dry) * mix;
            const auto output = dry + (mixed - dry) * wet;

            buffer.setSample (channel, i, output);
        }
    }

    if (blockReduction > 0.0f)
        waives::dsp::updatePeak (gainReductionDb, blockReduction);

    activeChannels.store (buffer.getNumChannels(), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCompressorAudioProcessor::createEditor()
{
    return new MyFirstCompressorAudioProcessorEditor (*this);
}

bool MyFirstCompressorAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstCompressorAudioProcessor::getName() const
{
    return "MyFirstCompressor";
}

bool MyFirstCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstCompressorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstCompressorAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstCompressorAudioProcessor::getNumPrograms()    { return numFactoryPresets; }
int MyFirstCompressorAudioProcessor::getCurrentProgram() { return currentProgram.load (std::memory_order_relaxed); }

void MyFirstCompressorAudioProcessor::setCurrentProgram (int index)
{
    applyFactoryPreset (index);
}

void MyFirstCompressorAudioProcessor::applyFactoryPreset (int index)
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

    apply (ParamIDs::threshold, preset.thresholdDb);
    apply (ParamIDs::ratio,     preset.ratio);
    apply (ParamIDs::attack,    preset.attackMs);
    apply (ParamIDs::release,   preset.releaseMs);
    apply (ParamIDs::knee,      preset.kneeDb);
    apply (ParamIDs::makeup,    preset.makeupDb);
    apply (ParamIDs::mix,       preset.mixPercent);

    currentProgram.store (index, std::memory_order_relaxed);
}

const juce::String MyFirstCompressorAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void MyFirstCompressorAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("programIndex", getCurrentProgram(), nullptr);

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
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
    return new MyFirstCompressorAudioProcessor();
}
