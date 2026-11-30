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
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatRatio (float ratio, int)     { return juce::String (ratio, 1) + ":1"; }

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
    // 0.1 ms and 10 ms, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;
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
        juce::NormalisableRange<float> { 1.0f, 20.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { -12.0f, 24.0f, 0.1f }, 0.0f,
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
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedMakeupGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedMakeupGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (makeupParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full makeup gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    envelopeGain = 1.0f;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstBusCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstBusCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstBusCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstBusCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstBusCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio       = juce::jmax (1.0f, ratioParameter->load());
    const auto kneeDb      = juce::jmax (0.0f, kneeParameter->load());
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedMakeupGain.setTargetValue (juce::Decibels::decibelsToGain (makeupParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // One-pole coefficients for the detector's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto slope = 1.0f - 1.0f / ratio;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel drives both, so the
        // image does not shift when only one side is loud.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        const auto levelDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb);
        const auto over = levelDb - thresholdDb;

        float reductionDb = 0.0f;

        if (kneeDb > 0.001f)
        {
            if (2.0f * over < -kneeDb)
                reductionDb = 0.0f;
            else if (2.0f * std::abs (over) <= kneeDb)
            {
                // Quadratic soft knee: the slope eases in over the knee width.
                const auto kneePosition = over + kneeDb * 0.5f;
                reductionDb = -slope * kneePosition * kneePosition / (2.0f * kneeDb);
            }
            else
                reductionDb = -slope * over;
        }
        else if (over > 0.0f)
            reductionDb = -slope * over;

        const auto targetGain = juce::Decibels::decibelsToGain (reductionDb);
        const auto coefficient = targetGain < envelopeGain ? attackCoefficient : releaseCoefficient;
        envelopeGain = coefficient * envelopeGain + (1.0f - coefficient) * targetGain;

        const auto makeupGain = smoothedMakeupGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // The dry side is added back sample-aligned: the compressor reports no
        // latency, so mix and bypass need no delay line.
        const auto gain = envelopeGain * makeupGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakReductionDb = juce::jmax (peakReductionDb,
                                      -juce::Decibels::gainToDecibels (envelopeGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstBusCompressorAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBusCompressorAudioProcessor::createEditor()
{
    return new MyFirstBusCompressorAudioProcessorEditor (*this);
}

bool MyFirstBusCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBusCompressorAudioProcessor::getName() const
{
    return "MyFirstBusCompressor";
}

bool MyFirstBusCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBusCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstBusCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstBusCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstBusCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstBusCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstBusCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstBusCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstBusCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstBusCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBusCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBusCompressorAudioProcessor();
}
