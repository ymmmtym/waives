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
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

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

        // "ms" must be tested first: every "ms" string also ends in "s".
        return trimmed.containsIgnoreCase ("ms") ? numeric : numeric * 1000.0f;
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

    // Shared gate state machine, one call per sample and per gate.
    void updateGate (float& envelope, bool& gateOpen, int& holdSamplesLeft, float& gain,
                     float detectorSample, float detectorCoefficient,
                     float openLevelDb, float closeLevelDb, int holdSamples,
                     float floorGain, float attackCoefficient, float releaseCoefficient) noexcept
    {
        envelope = juce::jmax (std::abs (detectorSample), envelope * detectorCoefficient);

        const auto levelDb = juce::Decibels::gainToDecibels (envelope, silenceFloorDb);

        if (levelDb >= openLevelDb)
        {
            gateOpen = true;
            holdSamplesLeft = holdSamples;
        }
        else if (gateOpen)
        {
            if (holdSamplesLeft > 0)
                --holdSamplesLeft;
            else if (levelDb < closeLevelDb)
                gateOpen = false;
        }

        const auto targetGain = gateOpen ? 1.0f : floorGain;
        const auto coefficient = targetGain > gain ? attackCoefficient : releaseCoefficient;
        gain = coefficient * gain + (1.0f - coefficient) * targetGain;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::midGate, versionHint }, "Mid Gate", true));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::sideGate, versionHint }, "Side Gate", true));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midThreshold, versionHint }, "Mid Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sideThreshold, versionHint }, "Side Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -35.0f,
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
        juce::ParameterID { ParamIDs::rangeDb, versionHint }, "Range",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::detectHpf, versionHint }, "Detect HPF",
        makeLogRange (20.0f, 500.0f, 90.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    // Monitoring the decoded mid or side makes setting the two thresholds a
    // matter of listening instead of guessing.
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::monitor, versionHint }, "Monitor",
        juce::StringArray { "Stereo", "Mid", "Side" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMidSideGateAudioProcessor::MyFirstMidSideGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midGateParameter       = apvts.getRawParameterValue (ParamIDs::midGate);
    sideGateParameter      = apvts.getRawParameterValue (ParamIDs::sideGate);
    midThresholdParameter  = apvts.getRawParameterValue (ParamIDs::midThreshold);
    sideThresholdParameter = apvts.getRawParameterValue (ParamIDs::sideThreshold);
    hysteresisParameter    = apvts.getRawParameterValue (ParamIDs::hysteresis);
    attackParameter        = apvts.getRawParameterValue (ParamIDs::attack);
    holdParameter          = apvts.getRawParameterValue (ParamIDs::hold);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    rangeParameter         = apvts.getRawParameterValue (ParamIDs::rangeDb);
    detectHpfParameter     = apvts.getRawParameterValue (ParamIDs::detectHpf);
    monitorParameter       = apvts.getRawParameterValue (ParamIDs::monitor);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideGateAudioProcessor::~MyFirstMidSideGateAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the gated signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    // The gates start open at unity: silence stays silent either way, and a
    // stream that begins above the threshold must not open with an attack ramp.
    midGateState.reset (1.0f);
    sideGateState.reset (1.0f);

    // Force the next block to write fresh detector coefficients.
    detectorFrequency = -1.0f;

    for (auto& filter : detectorFilters)
        filter.reset();

    midOpen.store (false, std::memory_order_relaxed);
    sideOpen.store (false, std::memory_order_relaxed);
    attenuationPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstMidSideGateAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstMidSideGateAudioProcessor::retuneDetector (double sampleRate, double frequency)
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
void MyFirstMidSideGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto midEnabled  = midGateParameter->load() > 0.5f;
    const auto sideEnabled = sideGateParameter->load() > 0.5f;
    const auto hysteresisDb = juce::jmax (0.0f, hysteresisParameter->load());
    const auto attackSec    = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec   = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto holdSamples  = (int) std::lround (juce::jmax (0.0f, holdParameter->load())
                                                 * 0.001f * (float) sampleRate);
    const auto floorGain    = juce::Decibels::decibelsToGain (juce::jmin (0.0f, rangeParameter->load()),
                                                              silenceFloorDb);

    const auto midOpenDb    = midThresholdParameter->load();
    const auto midCloseDb   = midOpenDb - hysteresisDb;
    const auto sideOpenDb   = sideThresholdParameter->load();
    const auto sideCloseDb  = sideOpenDb - hysteresisDb;

    const auto monitor = (MonitorMode) juce::jlimit (0, 2, (int) monitorParameter->load());

    retuneDetector (sampleRate, (double) detectHpfParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // One-pole coefficients for the gain ramps. Recalculated per block, never
    // per sample.
    const auto attackCoefficient   = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient  = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto detectorCoefficient = (float) std::exp (-1.0 / (detectorReleaseSeconds * sampleRate));

    float peakAttenuationDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto left  = buffer.getSample (0, sample);
        const auto right = numChannels > 1 ? buffer.getSample (1, sample) : left;

        const auto mid  = 0.5f * (left + right);
        const auto side = 0.5f * (left - right);

        // Each gate detects on its own channel, so wide noise can be removed
        // without touching the centre image. The high pass keeps rumble from
        // holding the side gate open.
        updateGate (midGateState.envelope, midGateState.open, midGateState.holdSamplesLeft,
                    midGateState.gain, detectorFilters[0].processSample (mid),
                    detectorCoefficient, midOpenDb, midCloseDb, holdSamples, floorGain,
                    attackCoefficient, releaseCoefficient);

        updateGate (sideGateState.envelope, sideGateState.open, sideGateState.holdSamplesLeft,
                    sideGateState.gain, detectorFilters[1].processSample (side),
                    detectorCoefficient, sideOpenDb, sideCloseDb, holdSamples, floorGain,
                    attackCoefficient, releaseCoefficient);

        const auto midGain  = midEnabled  ? midGateState.gain  : 1.0f;
        const auto sideGain = sideEnabled ? sideGateState.gain : 1.0f;

        const auto gatedMid  = mid * midGain;
        const auto gatedSide = side * sideGain;

        float outLeft = 0.0f, outRight = 0.0f;

        switch (monitor)
        {
            case midOnly:
                outLeft = outRight = gatedMid;
                break;

            case sideOnly:
                outLeft = gatedSide;
                outRight = -gatedSide;
                break;

            case stereo:
            default:
                outLeft  = gatedMid + gatedSide;
                outRight = gatedMid - gatedSide;
                break;
        }

        const auto wet = smoothedWet.getNextValue();
        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * left);

        if (numChannels > 1)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * right);

        peakAttenuationDb = juce::jmax (peakAttenuationDb,
                                        -juce::Decibels::gainToDecibels (juce::jmin (midGain, sideGain),
                                                                         silenceFloorDb));
    }

    midOpen.store (midGateState.open, std::memory_order_relaxed);
    sideOpen.store (sideGateState.open, std::memory_order_relaxed);
    waives::dsp::updatePeak (attenuationPeakDb, peakAttenuationDb);
}

float MyFirstMidSideGateAudioProcessor::getAttenuationDb() const noexcept
{
    return attenuationPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideGateAudioProcessor::createEditor()
{
    return new MyFirstMidSideGateAudioProcessorEditor (*this);
}

bool MyFirstMidSideGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideGateAudioProcessor::getName() const
{
    return "MyFirstMidSideGate";
}

bool MyFirstMidSideGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideGateAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMidSideGateAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMidSideGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideGateAudioProcessor();
}
