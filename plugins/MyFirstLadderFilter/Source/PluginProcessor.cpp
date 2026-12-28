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
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatHertz (float hertz, int)
    {
        return std::round (hertz) >= 1000.0f
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (hertz, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    // The cutoff coefficient needs a tan(); refreshing it every 16 samples
    // keeps a sweep smooth without doing trig on every sample.
    constexpr int coefficientInterval = 16;

    // Feedback at 4.0 is the classic self-oscillation threshold for this
    // topology.
    constexpr float maxFeedback = 4.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLadderFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::cutoff, versionHint }, "Cutoff",
        makeLogRange (20.0f, 20000.0f, 1000.0f), 1000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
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

MyFirstLadderFilterAudioProcessor::MyFirstLadderFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    cutoffParameter    = apvts.getRawParameterValue (ParamIDs::cutoff);
    resonanceParameter = apvts.getRawParameterValue (ParamIDs::resonance);
    driveParameter     = apvts.getRawParameterValue (ParamIDs::drive);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLadderFilterAudioProcessor::~MyFirstLadderFilterAudioProcessor() = default;

//==============================================================================
void MyFirstLadderFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedCutoff.reset (sampleRate, rampSeconds);
    smoothedCutoff.setCurrentAndTargetValue (cutoffParameter->load());

    smoothedResonance.reset (sampleRate, rampSeconds);
    smoothedResonance.setCurrentAndTargetValue (resonanceParameter->load());

    smoothedDriveDb.reset (sampleRate, rampSeconds);
    smoothedDriveDb.setCurrentAndTargetValue (driveParameter->load());

    smoothedOutputDb.reset (sampleRate, rampSeconds);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& filter : filters)
    {
        filter.reset();
        filter.setCutoff (smoothedCutoff.getCurrentValue(), sampleRate);
    }
}

void MyFirstLadderFilterAudioProcessor::releaseResources()
{
}

bool MyFirstLadderFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLadderFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLadderFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLadderFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    smoothedCutoff.setTargetValue (cutoffParameter->load());
    smoothedResonance.setTargetValue (resonanceParameter->load());
    smoothedDriveDb.setTargetValue (driveParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto processedChannels = juce::jmin (numChannels, (int) filters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto cutoff = smoothedCutoff.getNextValue();
        const auto feedback = maxFeedback * smoothedResonance.getNextValue() * 0.01f;
        const auto driveDb = smoothedDriveDb.getNextValue();
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();
        const auto driveGain = juce::Decibels::decibelsToGain (driveDb);

        if (sample % coefficientInterval == 0)
        {
            for (auto& filter : filters)
                filter.setCutoff (cutoff, sampleRate);
        }

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            // Drive is deliberately a no-op at 0 dB so the default is the
            // linear ladder rather than a slightly saturated one.
            const auto driven = driveDb > 0.001f ? std::tanh (driveGain * dry) : dry;
            const auto filtered = filters[(size_t) channel].processSample (driven, feedback);
            const auto processed = filtered * outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLadderFilterAudioProcessor::createEditor()
{
    return new MyFirstLadderFilterAudioProcessorEditor (*this);
}

bool MyFirstLadderFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLadderFilterAudioProcessor::getName() const
{
    return "MyFirstLadderFilter";
}

bool MyFirstLadderFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLadderFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstLadderFilterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstLadderFilterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstLadderFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLadderFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLadderFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLadderFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLadderFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLadderFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLadderFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLadderFilterAudioProcessor();
}
