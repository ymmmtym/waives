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

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatHertz (float hertz, int)     { return juce::String (hertz, 0) + " Hz"; }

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

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // The shortest ramp the smoothers allow; the parameter ranges start at
    // 0.1 ms and 5 ms, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // The detector follows peaks, not individual samples: a steady tone crosses
    // zero every half period, and a gate that reacted to that would chatter on
    // every zero crossing. 20 ms bridges the gap down to well below 50 Hz.
    constexpr double detectorReleaseSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstNoiseGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hysteresis, versionHint }, "Hysteresis",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 5.0f), 1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hold, versionHint }, "Hold",
        juce::NormalisableRange<float> { 0.0f, 500.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 2000.0f, 150.0f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::floorDb, versionHint }, "Floor",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::detectHpf, versionHint }, "Detect HPF",
        makeLogRange (20.0f, 500.0f, 90.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstNoiseGateAudioProcessor::MyFirstNoiseGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter  = apvts.getRawParameterValue (ParamIDs::threshold);
    hysteresisParameter = apvts.getRawParameterValue (ParamIDs::hysteresis);
    attackParameter     = apvts.getRawParameterValue (ParamIDs::attack);
    holdParameter       = apvts.getRawParameterValue (ParamIDs::hold);
    releaseParameter    = apvts.getRawParameterValue (ParamIDs::release);
    floorParameter      = apvts.getRawParameterValue (ParamIDs::floorDb);
    detectHpfParameter  = apvts.getRawParameterValue (ParamIDs::detectHpf);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstNoiseGateAudioProcessor::~MyFirstNoiseGateAudioProcessor() = default;

//==============================================================================
void MyFirstNoiseGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the gated signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    // The gate starts closed at the floor gain: a stream that begins with
    // silence must not leak a block of noise before the detector reacts.
    gateOpenState = false;
    holdSamplesLeft = 0;
    detectorEnvelope = 0.0f;
    currentGain = juce::Decibels::decibelsToGain (juce::jmin (0.0f, floorParameter->load()),
                                                  silenceFloorDb);

    // Force the next block to write fresh detector coefficients.
    detectorFrequency = -1.0f;

    for (auto& filter : detectorFilters)
        filter.reset();

    gateOpen.store (false, std::memory_order_relaxed);
    attenuationPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstNoiseGateAudioProcessor::releaseResources()
{
}

bool MyFirstNoiseGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstNoiseGateAudioProcessor::retuneDetector (double sampleRate, double frequency)
{
    const auto clamped = (float) juce::jlimit (10.0, 1000.0, frequency);

    if (std::abs (clamped - detectorFrequency) < 0.01f)
        return;

    detectorFrequency = clamped;

    const auto coefficients = waives::dsp::highPass (sampleRate, (double) clamped, 0.707);

    for (auto& filter : detectorFilters)
    {
        filter.setCoefficients (coefficients);
        filter.reset();
    }
}

//==============================================================================
void MyFirstNoiseGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstNoiseGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstNoiseGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto thresholdDb  = thresholdParameter->load();
    const auto hysteresisDb = juce::jmax (0.0f, hysteresisParameter->load());
    const auto attackSec    = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec   = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto holdSamples  = (int) std::lround (juce::jmax (0.0f, holdParameter->load())
                                                 * 0.001f * (float) sampleRate);
    const auto floorGain    = juce::Decibels::decibelsToGain (juce::jmin (0.0f, floorParameter->load()),
                                                              silenceFloorDb);

    retuneDetector (sampleRate, (double) detectHpfParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // One-pole coefficients for the gain ramp. Recalculated per block, never
    // per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto detectorCoefficient = (float) std::exp (-1.0 / (detectorReleaseSeconds * sampleRate));

    const auto closeThresholdDb = thresholdDb - hysteresisDb;
    const auto maxFilteredChannels = (int) detectorFilters.size();

    float peakAttenuationDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector on the high-passed signal: the loudest channel
        // drives both, so the image does not shift and rumble cannot open the
        // gate.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto value = buffer.getSample (channel, sample);
            const auto filtered = channel < maxFilteredChannels
                                      ? detectorFilters[(size_t) channel].processSample (value)
                                      : value;

            detector = juce::jmax (detector, std::abs (filtered));
        }

        detectorEnvelope = juce::jmax (detector, detectorEnvelope * detectorCoefficient);

        const auto levelDb = juce::Decibels::gainToDecibels (detectorEnvelope, silenceFloorDb);

        if (levelDb >= thresholdDb)
        {
            gateOpenState = true;
            holdSamplesLeft = holdSamples;
        }
        else if (gateOpenState)
        {
            if (holdSamplesLeft > 0)
                --holdSamplesLeft;
            else if (levelDb < closeThresholdDb)
                gateOpenState = false;
        }

        const auto targetGain = gateOpenState ? 1.0f : floorGain;
        const auto coefficient = targetGain > currentGain ? attackCoefficient : releaseCoefficient;
        currentGain = coefficient * currentGain + (1.0f - coefficient) * targetGain;

        const auto wet = smoothedWet.getNextValue();
        const auto gain = currentGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakAttenuationDb = juce::jmax (peakAttenuationDb,
                                        -juce::Decibels::gainToDecibels (currentGain, silenceFloorDb));
    }

    gateOpen.store (gateOpenState, std::memory_order_relaxed);
    waives::dsp::updatePeak (attenuationPeakDb, peakAttenuationDb);
}

float MyFirstNoiseGateAudioProcessor::getAttenuationDb() const noexcept
{
    return attenuationPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstNoiseGateAudioProcessor::createEditor()
{
    return new MyFirstNoiseGateAudioProcessorEditor (*this);
}

bool MyFirstNoiseGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstNoiseGateAudioProcessor::getName() const
{
    return "MyFirstNoiseGate";
}

bool MyFirstNoiseGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstNoiseGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstNoiseGateAudioProcessor::isMidiEffect() const { return false; }
double MyFirstNoiseGateAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstNoiseGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstNoiseGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstNoiseGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstNoiseGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstNoiseGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstNoiseGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstNoiseGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstNoiseGateAudioProcessor();
}
