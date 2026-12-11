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
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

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

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    constexpr float minimumTimeSeconds = 1.0e-4f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDuckerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 60.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 200.0f, 10.0f), 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 2000.0f, 200.0f), 250.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hold, versionHint }, "Hold",
        makeLogRange (0.0f, 500.0f, 60.0f), 40.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDuckerAudioProcessor::MyFirstDuckerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          // Optional key input. Disabled by default so a track
                          // that never wires a sidechain still loads.
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    depthParameter     = apvts.getRawParameterValue (ParamIDs::depth);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    holdParameter      = apvts.getRawParameterValue (ParamIDs::hold);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDuckerAudioProcessor::~MyFirstDuckerAudioProcessor() = default;

//==============================================================================
void MyFirstDuckerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getMainBusNumInputChannels(), getMainBusNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    // A session saved with the bypass engaged starts bypassed, so the first
    // block does not ramp down from full ducking.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    envelopeGain = 1.0f;
    holdCounter = 0;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstDuckerAudioProcessor::releaseResources()
{
}

bool MyFirstDuckerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    if (input != output)
        return false;

    if (input != juce::AudioChannelSet::mono() && input != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto& sidechain = layouts.inputBuses[1];

        if (! sidechain.isDisabled()
            && sidechain != juce::AudioChannelSet::mono()
            && sidechain != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

//==============================================================================
void MyFirstDuckerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDuckerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDuckerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                   bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto outputChannels = juce::jmin (getMainBusNumOutputChannels(), buffer.getNumChannels());

    if (numSamples <= 0 || outputChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // The sidechain bus is only usable when the host enabled it *and* the block
    // really carries its channels. Otherwise the main input is the key, which
    // keeps a plugin without a wired sidechain useful.
    auto* sidechainBus = getBus (true, 1);
    const auto mainInputs = getMainBusNumInputChannels();
    const auto totalInputs = getTotalNumInputChannels();

    const bool hasSidechain = sidechainBus != nullptr
                              && sidechainBus->isEnabled()
                              && sidechainBus->getNumberOfChannels() > 0
                              && totalInputs > mainInputs
                              && totalInputs <= buffer.getNumChannels();

    juce::AudioBuffer<float> sidechainBuffer;

    if (hasSidechain)
        sidechainBuffer = getBusBuffer (buffer, true, 1);

    usingSidechain.store (hasSidechain, std::memory_order_relaxed);

    const auto thresholdDb = thresholdParameter->load();
    const auto depthDb     = juce::jmax (0.0f, depthParameter->load());
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto holdSamples = (int) std::lround (juce::jmax (0.0f, holdParameter->load()) * 0.001f * sampleRate);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // One-pole coefficients for the two time constants. They are recalculated
    // per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    const auto detectorChannels = hasSidechain ? sidechainBuffer.getNumChannels() : outputChannels;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest key channel drives both output
        // channels, so ducking never pulls the stereo image to one side.
        float detector = 0.0f;

        for (int channel = 0; channel < detectorChannels; ++channel)
        {
            const auto key = hasSidechain ? sidechainBuffer.getSample (channel, sample)
                                          : buffer.getSample (channel, sample);
            detector = juce::jmax (detector, std::abs (key));
        }

        const auto overDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb) - thresholdDb;

        // 1:1 ducking above the threshold, capped at the depth control.
        const auto targetGain = overDb > 0.0f
                                    ? juce::Decibels::decibelsToGain (-juce::jmin (depthDb, overDb))
                                    : 1.0f;

        if (targetGain < envelopeGain)
        {
            envelopeGain = attackCoefficient * envelopeGain + (1.0f - attackCoefficient) * targetGain;
            holdCounter = holdSamples;
        }
        else if (holdCounter > 0)
        {
            --holdCounter;
        }
        else
        {
            envelopeGain = releaseCoefficient * envelopeGain + (1.0f - releaseCoefficient) * targetGain;
        }

        const auto wet = smoothedWet.getNextValue();
        const auto gain = envelopeGain * wet + (1.0f - wet);

        for (int channel = 0; channel < outputChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakReductionDb = juce::jmax (peakReductionDb,
                                      -juce::Decibels::gainToDecibels (envelopeGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstDuckerAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDuckerAudioProcessor::createEditor()
{
    return new MyFirstDuckerAudioProcessorEditor (*this);
}

bool MyFirstDuckerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDuckerAudioProcessor::getName() const
{
    return "MyFirstDucker";
}

bool MyFirstDuckerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDuckerAudioProcessor::producesMidi() const { return false; }
bool MyFirstDuckerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDuckerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDuckerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDuckerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDuckerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDuckerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDuckerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDuckerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDuckerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDuckerAudioProcessor();
}
