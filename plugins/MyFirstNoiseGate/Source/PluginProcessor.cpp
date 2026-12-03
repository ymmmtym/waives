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
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatHertz (float hertz, int)     { return juce::String (hertz, 1) + " Hz"; }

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

    // The shortest ramp the smoothers allow; the parameter ranges start above
    // it, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;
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
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 3.0f,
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
        juce::NormalisableRange<float> { 0.0f, 500.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 2000.0f, 150.0f), 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { -90.0f, 0.0f, 0.1f }, -60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain",
        makeLogRange (20.0f, 500.0f, 100.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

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
    rangeParameter      = apvts.getRawParameterValue (ParamIDs::range);
    sidechainParameter  = apvts.getRawParameterValue (ParamIDs::sidechain);
    mixParameter        = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstNoiseGateAudioProcessor::~MyFirstNoiseGateAudioProcessor() = default;

//==============================================================================
void MyFirstNoiseGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    gateGain = 1.0f;
    detectorEnvelope = 0.0f;
    gateOpen = false;
    holdCounter = 0;

    for (auto& filter : sidechainFilters)
        filter.reset();

    sidechainFrequency = -1.0f;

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
    const auto rangeDb      = juce::jmin (0.0f, rangeParameter->load());
    const auto attackSec    = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec   = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto holdSamples  = (int) std::lround (juce::jmax (0.0f, holdParameter->load())
                                                 * 0.001 * sampleRate);

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedWet.setTargetValue (wetTarget);

    // Retuning the detector filter is cheap and only happens when the knob
    // actually moves; resetting the state avoids a click in the detector.
    const auto sidechainHz = sidechainParameter->load();

    if (std::abs (sidechainHz - sidechainFrequency) > 0.5f)
    {
        const auto coefficients = waives::dsp::highPass (sampleRate, sidechainHz, 0.707);

        for (auto& filter : sidechainFilters)
        {
            filter.setCoefficients (coefficients);
            filter.reset();
        }

        sidechainFrequency = sidechainHz;
    }

    // One-pole coefficients for the gate's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto closedGain = juce::Decibels::decibelsToGain (rangeDb);
    const auto closeThresholdDb = thresholdDb - hysteresisDb;

    // A 5 ms peak-hold on the detector keeps the gate open through the zero
    // crossings of a steady tone, which would otherwise close it every cycle.
    const auto detectorDecay = (float) std::exp (-1.0 / (0.005 * sampleRate));

    float peakAttenuationDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel drives both, so the image
        // does not shift when only one side is above the threshold.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto filtered = sidechainFilters[(size_t) channel].processSample (
                buffer.getSample (channel, sample));
            detector = juce::jmax (detector, std::abs (filtered));
        }

        detectorEnvelope = juce::jmax (detector, detectorEnvelope * detectorDecay);

        const auto levelDb = juce::Decibels::gainToDecibels (detectorEnvelope, silenceFloorDb);

        if (levelDb >= thresholdDb)
        {
            gateOpen = true;
            holdCounter = holdSamples;
        }
        else if (gateOpen)
        {
            if (levelDb < closeThresholdDb)
            {
                // Only count down once the signal is clear of the hysteresis
                // band, so a level hovering at the threshold cannot chatter.
                if (holdCounter > 0)
                    --holdCounter;
                else
                    gateOpen = false;
            }
            else
            {
                holdCounter = holdSamples;
            }
        }

        const auto targetGain = gateOpen ? 1.0f : closedGain;
        const auto coefficient = targetGain > gateGain ? attackCoefficient : releaseCoefficient;
        gateGain = coefficient * gateGain + (1.0f - coefficient) * targetGain;

        const auto wet = smoothedWet.getNextValue();

        // The gate reports no latency, so the dry side needs no delay line and
        // mix / bypass stay sample-aligned.
        const auto gain = gateGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakAttenuationDb = juce::jmax (peakAttenuationDb,
                                        -juce::Decibels::gainToDecibels (gateGain, silenceFloorDb));
    }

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
