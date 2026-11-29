#include "PluginProcessor.h"
#include "PluginEditor.h"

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

    // Hosts (and the CLAP validator) require value -> text -> value -> text to
    // be stable, so every parameter formats itself instead of using JUCE's
    // default seven decimals.
    juce::String formatDecibels (float db, int)    { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatRatio (float ratio, int)     { return juce::String (ratio, 1) + " : 1"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        if (milliseconds >= 100.0f)
            return juce::String (milliseconds / 1000.0f, 2) + " s";

        return juce::String (milliseconds, milliseconds < 10.0f ? 2 : 0) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    juce::String formatFrequency (float hz, int)
    {
        return hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + " kHz"
                             : juce::String (hz, 0) + " Hz";
    }

    float parseFrequency (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    // Sidechain filter Q. A gentle slope is enough to stop a kick from ducking
    // the whole mix, without turning the compressor into a de-esser.
    constexpr double sidechainQ = 0.707;

    struct FactoryPreset
    {
        const char* name;
        float thresholdDb;
        float ratio;
        float attackMs;
        float releaseMs;
        float kneeDb;
        float sidechainHz;
        float makeupDb;
        float mixPercent;
    };

    constexpr FactoryPreset factoryPresets[] = {
        { "Default",        -18.0f,  4.0f,  10.0f, 120.0f,  6.0f,  80.0f,  0.0f, 100.0f },
        { "Glue bus",       -24.0f,  2.0f,  30.0f, 250.0f,  8.0f, 100.0f,  4.0f, 100.0f },
        { "Vocal leveler",  -28.0f,  4.0f,   5.0f,  80.0f,  4.0f, 160.0f,  6.0f, 100.0f },
        { "Drum punch",     -20.0f,  8.0f,   3.0f,  60.0f,  2.0f,  40.0f,  8.0f, 100.0f },
        { "Parallel crush", -40.0f, 12.0f,   1.0f,  50.0f,  0.0f,  20.0f, 10.0f,  35.0f },
    };

    constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBusCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        makeLogRange (1.0f, 20.0f, 4.0f), 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain",
        makeLogRange (20.0f, 500.0f, 80.0f), 80.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatFrequency)
            .withValueFromStringFunction (parseFrequency)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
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

//==============================================================================
MyFirstBusCompressorAudioProcessor::MyFirstBusCompressorAudioProcessor()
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
    sidechainParameter = apvts.getRawParameterValue (ParamIDs::sidechain);
    makeupParameter    = apvts.getRawParameterValue (ParamIDs::makeup);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstBusCompressorAudioProcessor::~MyFirstBusCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstBusCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    detector.prepare (sampleRate,
                      (double) attackParameter->load(),
                      (double) releaseParameter->load());

    currentSidechainHz = sidechainParameter->load();
    updateSidechainCoefficients();

    for (auto& filter : sidechainFilters)
        filter.reset();

    snapSmoothersToTargets();

    gainReduction.store (0.0f, std::memory_order_relaxed);

    for (auto& level : meterLevels)
        level.store (0.0f, std::memory_order_relaxed);
}

void MyFirstBusCompressorAudioProcessor::releaseResources()
{
    detector.reset();

    for (auto& filter : sidechainFilters)
        filter.reset();
}

void MyFirstBusCompressorAudioProcessor::snapSmoothersToTargets() noexcept
{
    constexpr double smoothingSeconds = 0.02;

    smoothedThreshold.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                             smoothingSeconds);
    smoothedRatio.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                         smoothingSeconds);
    smoothedKnee.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                        smoothingSeconds);
    smoothedMakeup.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                          smoothingSeconds);
    smoothedMix.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                       smoothingSeconds);
    smoothedWet.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                       smoothingSeconds);
    smoothedAttack.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                          smoothingSeconds);
    smoothedRelease.reset (currentSampleRate.load() > 0.0 ? currentSampleRate.load() : 44100.0,
                           smoothingSeconds);

    smoothedThreshold.setCurrentAndTargetValue (thresholdParameter->load());
    smoothedRatio.setCurrentAndTargetValue (ratioParameter->load());
    smoothedKnee.setCurrentAndTargetValue (kneeParameter->load());
    smoothedMakeup.setCurrentAndTargetValue (makeupParameter->load());
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
    smoothedAttack.setCurrentAndTargetValue (attackParameter->load());
    smoothedRelease.setCurrentAndTargetValue (releaseParameter->load());
}

void MyFirstBusCompressorAudioProcessor::updateSidechainCoefficients() noexcept
{
    const auto coefficients = waives::dsp::highPass (getCurrentSampleRate(), currentSidechainHz,
                                                     sidechainQ);

    for (auto& filter : sidechainFilters)
        filter.setCoefficients (coefficients);
}

bool MyFirstBusCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainOutput = layouts.getMainOutputChannelSet();
    const auto& mainInput  = layouts.getMainInputChannelSet();

    if (mainOutput != mainInput)
        return false;

    return mainOutput == juce::AudioChannelSet::mono()
        || mainOutput == juce::AudioChannelSet::stereo();
}

//==============================================================================
void MyFirstBusCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    // The compressor adds no latency, but the host's bypass still goes through
    // the same fade so the transition does not click.
    hostBypassRequested.store (true, std::memory_order_relaxed);
    processBlock (buffer, midiMessages);
    hostBypassRequested.store (false, std::memory_order_relaxed);
}

void MyFirstBusCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numOutputChannels = juce::jmin (getTotalNumOutputChannels(), buffer.getNumChannels());

    for (int channel = getTotalNumInputChannels(); channel < numOutputChannels; ++channel)
        buffer.clear (channel, 0, numSamples);

    const int channelsToProcess = juce::jmin (numOutputChannels, 2);

    smoothedThreshold.setTargetValue (thresholdParameter->load());
    smoothedRatio.setTargetValue (ratioParameter->load());
    smoothedKnee.setTargetValue (kneeParameter->load());
    smoothedMakeup.setTargetValue (makeupParameter->load());
    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);
    smoothedAttack.setTargetValue (attackParameter->load());
    smoothedRelease.setTargetValue (releaseParameter->load());

    const bool bypassed = hostBypassRequested.load (std::memory_order_relaxed)
                       || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto sampleRate = getCurrentSampleRate();

    // exp() for the detector coefficients is done once per retune window, not
    // per sample.
    constexpr int retuneInterval = 32;

    for (int offset = 0; offset < numSamples; offset += retuneInterval)
    {
        const int step = juce::jmin (retuneInterval, numSamples - offset);

        if (smoothedAttack.isSmoothing() || smoothedRelease.isSmoothing())
        {
            smoothedAttack.skip (step);
            smoothedRelease.skip (step);

            detector.setTimes (sampleRate,
                               (double) smoothedAttack.getCurrentValue(),
                               (double) smoothedRelease.getCurrentValue());
        }

        const auto sidechainHz = sidechainParameter->load();

        if (std::abs (sidechainHz - currentSidechainHz) > 0.5f)
        {
            currentSidechainHz = sidechainHz;
            updateSidechainCoefficients();
        }

        for (int i = 0; i < step; ++i)
        {
            const int index = offset + i;

            const auto threshold = smoothedThreshold.getNextValue();
            const auto ratio = smoothedRatio.getNextValue();
            const auto knee = smoothedKnee.getNextValue();
            const auto makeup = smoothedMakeup.getNextValue();
            const auto mix = smoothedMix.getNextValue();
            const auto wetAmount = smoothedWet.getNextValue();

            // One detector for both channels: a bus compressor has to move the
            // stereo image as one unit, or the centre drifts when one side is
            // louder.
            float magnitude = 0.0f;

            for (int channel = 0; channel < channelsToProcess; ++channel)
            {
                const auto sidechainSample = sidechainFilters[(size_t) channel].processSample (
                                                 buffer.getSample (channel, index));
                magnitude = juce::jmax (magnitude, std::abs (sidechainSample));
            }

            const auto levelDb = detector.processMagnitude (magnitude);
            const auto reductionDb = waives::compressor::gainReductionDb (levelDb, threshold,
                                                                          ratio, knee);
            const auto gain = waives::compressor::decibelsToGain (makeup - reductionDb);

            for (int channel = 0; channel < channelsToProcess; ++channel)
            {
                const auto dry = buffer.getSample (channel, index);
                const auto wet = dry * gain;

                const auto mixed = mix >= 1.0f ? wet : dry + (wet - dry) * mix;
                const auto output = wetAmount >= 1.0f ? mixed
                                                      : dry + (mixed - dry) * wetAmount;

                buffer.setSample (channel, index, output);
                waives::dsp::updatePeak (meterLevels[(size_t) channel], std::abs (output));
            }

            waives::dsp::updatePeak (gainReduction, reductionDb);
        }
    }

    activeChannels.store (numOutputChannels, std::memory_order_relaxed);
}

float MyFirstBusCompressorAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReduction.exchange (0.0f, std::memory_order_relaxed);
}

float MyFirstBusCompressorAudioProcessor::getMeterLevel (int channel) const noexcept
{
    if (! juce::isPositiveAndBelow (channel, (int) meterLevels.size()))
        return 0.0f;

    return meterLevels[(size_t) channel].exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBusCompressorAudioProcessor::createEditor()
{
    return new MyFirstBusCompressorAudioProcessorEditor (*this);
}

bool MyFirstBusCompressorAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstBusCompressorAudioProcessor::getName() const
{
    return "MyFirstBusCompressor";
}

bool MyFirstBusCompressorAudioProcessor::acceptsMidi() const   { return false; }
bool MyFirstBusCompressorAudioProcessor::producesMidi() const  { return false; }
bool MyFirstBusCompressorAudioProcessor::isMidiEffect() const  { return false; }

double MyFirstBusCompressorAudioProcessor::getTailLengthSeconds() const
{
    // Long enough for the release to bring the gain back up after the input
    // stops.
    return 1.0;
}

//==============================================================================
int MyFirstBusCompressorAudioProcessor::getNumPrograms()     { return numFactoryPresets; }
int MyFirstBusCompressorAudioProcessor::getCurrentProgram()  { return currentProgram.load (std::memory_order_relaxed); }

void MyFirstBusCompressorAudioProcessor::setCurrentProgram (int index)
{
    applyFactoryPreset (index);
}

void MyFirstBusCompressorAudioProcessor::applyFactoryPreset (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return;

    const auto& preset = factoryPresets[index];

    // Notifying the host keeps its preset display and automation in step.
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
    apply (ParamIDs::sidechain, preset.sidechainHz);
    apply (ParamIDs::makeup,    preset.makeupDb);
    apply (ParamIDs::mix,       preset.mixPercent);

    currentProgram.store (index, std::memory_order_relaxed);
}

const juce::String MyFirstBusCompressorAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void MyFirstBusCompressorAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstBusCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("programIndex", getCurrentProgram(), nullptr);

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBusCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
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
    return new MyFirstBusCompressorAudioProcessor();
}
