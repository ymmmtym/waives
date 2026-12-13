#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // The retune range stays under a second, so the unit never changes and the
    // text round-trips exactly.
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (std::round (milliseconds), 0) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        return text.getFloatValue();
    }

    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    // Below this the correction is inaudible and the two static read taps would
    // comb, so the shifter hands the delayed dry signal through instead.
    constexpr float engagementThresholdCents = 2.0f;

    constexpr double referenceA4 = 440.0;
    constexpr double engagementSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoTuneAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::retune, versionHint }, "Retune",
        makeLogRange (5.0f, 500.0f, 40.0f), 20.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::key, versionHint }, "Key",
        juce::StringArray { "C", "C#", "D", "D#", "E", "F",
                            "F#", "G", "G#", "A", "A#", "B" }, 0));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::scale, versionHint }, "Scale",
        juce::StringArray { "Chromatic", "Major", "Minor" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAutoTuneAudioProcessor::MyFirstAutoTuneAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = apvts.getRawParameterValue (ParamIDs::amount);
    retuneParameter = apvts.getRawParameterValue (ParamIDs::retune);
    keyParameter    = apvts.getRawParameterValue (ParamIDs::key);
    scaleParameter  = apvts.getRawParameterValue (ParamIDs::scale);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoTuneAudioProcessor::~MyFirstAutoTuneAudioProcessor() = default;

//==============================================================================
void MyFirstAutoTuneAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    tracker.prepare (sampleRate);
    shifter.prepare (getTotalNumOutputChannels(), sampleRate);
    monoBuffer.setSize (1, juce::jmax (samplesPerBlock, 1024));

    smoothedEngagement.reset (sampleRate, engagementSeconds);
    smoothedEngagement.setCurrentAndTargetValue (0.0f);

    smoothedOutputGain.reset (sampleRate, engagementSeconds);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    detectedFrequency.store (0.0, std::memory_order_relaxed);
    appliedCents.store (0.0f, std::memory_order_relaxed);

    // Publishing the latency from prepareToPlay is safe; the audio thread never
    // calls setLatencySamples().
    setLatencySamples (shifter.getLatencySamples());
}

void MyFirstAutoTuneAudioProcessor::releaseResources()
{
}

bool MyFirstAutoTuneAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAutoTuneAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoTuneAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    // JUCE's default bypass drops the reported latency; routing through the
    // shifter's dry tap keeps the bypassed signal aligned with the host's
    // latency compensation.
    processInternal (buffer, true);
}

void MyFirstAutoTuneAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    for (int channel = numChannels; channel < buffer.getNumChannels(); ++channel)
        buffer.clear (channel, 0, numSamples);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto amount = juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f);
    const auto mix = juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);
    const auto key = (int) std::lround (keyParameter->load());
    const auto scale = (int) std::lround (scaleParameter->load());
    const auto retuneMilliseconds = juce::jmax (1.0f, retuneParameter->load());

    const auto ratioCoefficient = (float) (1.0 - std::exp (
        -1.0 / ((double) retuneMilliseconds * 0.001 * currentSampleRate.load())));
    shifter.setRatioSmoothing (ratioCoefficient);

    smoothedOutputGain.setTargetValue (
        bypassed ? 1.0f : juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto chunkSize = monoBuffer.getNumSamples();

    for (int start = 0; start < numSamples; start += chunkSize)
    {
        const auto length = juce::jmin (chunkSize, numSamples - start);

        auto* mono = monoBuffer.getWritePointer (0);

        if (numChannels > 1)
        {
            const auto* left  = buffer.getReadPointer (0, start);
            const auto* right = buffer.getReadPointer (1, start);

            for (int i = 0; i < length; ++i)
                mono[i] = 0.5f * (left[i] + right[i]);
        }
        else
        {
            juce::FloatVectorOperations::copy (mono, buffer.getReadPointer (0, start), length);
        }

        tracker.process (mono, length);

        const auto detection = tracker.getDetection();
        auto targetCents = 0.0f;

        if (detection.valid && detection.confidence >= 0.6 && amount > 0.0f)
        {
            const auto exactMidi = 69.0 + 12.0 * std::log2 (detection.frequency / referenceA4);
            const auto snapped = waives::autotune::quantiseNote (exactMidi, key, scale);
            targetCents = (float) (100.0 * (snapped - exactMidi)) * amount;
        }

        detectedFrequency.store (detection.valid ? detection.frequency : 0.0,
                                 std::memory_order_relaxed);
        appliedCents.store (bypassed ? 0.0f : targetCents, std::memory_order_relaxed);

        shifter.setTargetRatio (std::pow (2.0, (double) targetCents / 1200.0));

        const auto engaged = ! bypassed && std::abs (targetCents) >= engagementThresholdCents
                                 ? 1.0f : 0.0f;
        smoothedEngagement.setTargetValue (engaged * mix);

        float* channelPointers[2] = { buffer.getWritePointer (0, start),
                                      numChannels > 1 ? buffer.getWritePointer (1, start)
                                                      : nullptr };

        shifter.process (channelPointers, numChannels, length, smoothedEngagement);

        for (int i = 0; i < length; ++i)
        {
            const auto gain = smoothedOutputGain.getNextValue();

            for (int channel = 0; channel < numChannels; ++channel)
                channelPointers[channel][i] *= gain;
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoTuneAudioProcessor::createEditor()
{
    return new MyFirstAutoTuneAudioProcessorEditor (*this);
}

bool MyFirstAutoTuneAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstAutoTuneAudioProcessor::getName() const
{
    return "MyFirstAutoTune";
}

bool MyFirstAutoTuneAudioProcessor::acceptsMidi() const { return false; }
bool MyFirstAutoTuneAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoTuneAudioProcessor::isMidiEffect() const { return false; }

double MyFirstAutoTuneAudioProcessor::getTailLengthSeconds() const
{
    return 0.1;
}

//==============================================================================
int MyFirstAutoTuneAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoTuneAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoTuneAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoTuneAudioProcessor::getProgramName (int) { return {}; }
void MyFirstAutoTuneAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoTuneAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto state = apvts.copyState(); state.isValid())
    {
        std::unique_ptr<juce::XmlElement> xml (state.createXml());
        copyXmlToBinary (*xml, destData);
    }
}


void MyFirstAutoTuneAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoTuneAudioProcessor();
}
