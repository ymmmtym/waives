#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    constexpr double rampSeconds = 0.02;

    // Linear half-width of the knee (K). The curve transitions from identity to
    // ceiling over [threshold - K, threshold + K] in linear amplitude space. K
    // is the linear distance from the threshold to (threshold + kneeDb), capped
    // at the threshold so the lower bound never goes below zero.
    float kneeWidthFor (float thresholdDb, float kneeDb) noexcept
    {
        const auto ceiling = juce::Decibels::decibelsToGain (thresholdDb);
        const auto start   = juce::Decibels::decibelsToGain (thresholdDb + kneeDb);
        return juce::jlimit (0.0f, ceiling, start - ceiling);
    }

    // Static transfer curve for one sample. Below the knee it is the identity,
    // above it the ceiling, and inside it the cubic keeps both the value and the
    // slope continuous, which is what stops the corner from splattering.
    float clipMagnitude (float magnitude, float threshold, float knee) noexcept
    {
        const auto effectiveKnee = juce::jmin (knee, threshold);

        if (effectiveKnee <= 1.0e-4f)
            return juce::jmin (magnitude, threshold);

        if (magnitude <= threshold - effectiveKnee)
            return magnitude;

        if (magnitude >= threshold + effectiveKnee)
            return threshold;

        const auto excess = magnitude - threshold + effectiveKnee;
        return magnitude - excess * excess / (4.0f * effectiveKnee);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstClipperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -3.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, 3.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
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

MyFirstClipperAudioProcessor::MyFirstClipperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstClipperAudioProcessor::~MyFirstClipperAudioProcessor() = default;

//==============================================================================
void MyFirstClipperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedThreshold.reset (sampleRate, rampSeconds);
    smoothedKnee.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    const auto thresholdDb = thresholdParameter->load();

    smoothedThreshold.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (thresholdDb));
    smoothedKnee.setCurrentAndTargetValue (kneeWidthFor (thresholdDb, kneeParameter->load()));
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstClipperAudioProcessor::releaseResources()
{
}

bool MyFirstClipperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstClipperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstClipperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstClipperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();

    smoothedThreshold.setTargetValue (juce::Decibels::decibelsToGain (thresholdDb));
    smoothedKnee.setTargetValue (kneeWidthFor (thresholdDb, kneeParameter->load()));
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    auto peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto threshold  = smoothedThreshold.getNextValue();
        const auto knee       = smoothedKnee.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry       = buffer.getSample (channel, sample);
            const auto magnitude = std::abs (dry);
            const auto clipped   = clipMagnitude (magnitude, threshold, knee);

            // Clipping is per channel: a loud left channel must not duck a quiet
            // right one. copysign keeps the sign the hard-clipped magnitude lost.
            const auto wetSample = std::copysign (clipped, dry) * outputGain;

            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));

            if (magnitude > clipped && magnitude > 0.0f)
                peakReductionDb = juce::jmax (peakReductionDb,
                                              -juce::Decibels::gainToDecibels (clipped / magnitude));
        }
    }

    publishGainReduction (peakReductionDb);
}

void MyFirstClipperAudioProcessor::publishGainReduction (float reductionDb) noexcept
{
    auto current = gainReductionPeakDb.load (std::memory_order_relaxed);

    while (reductionDb > current
           && ! gainReductionPeakDb.compare_exchange_weak (current, reductionDb,
                                                           std::memory_order_relaxed))
    {
    }
}

float MyFirstClipperAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstClipperAudioProcessor::createEditor()
{
    return new MyFirstClipperAudioProcessorEditor (*this);
}

bool MyFirstClipperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstClipperAudioProcessor::getName() const
{
    return "MyFirstClipper";
}

bool MyFirstClipperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstClipperAudioProcessor::producesMidi() const { return false; }
bool MyFirstClipperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstClipperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstClipperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstClipperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstClipperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstClipperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstClipperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstClipperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstClipperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstClipperAudioProcessor();
}
