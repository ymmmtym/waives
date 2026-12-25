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
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // The feedback that turns the four-pole ladder into a resonator. At this
    // value the loop is on the edge of self-oscillation; tanh in the loop keeps
    // it bounded above it.
    constexpr float maxFeedback = 4.0f;

    // Retune at control rate: one tan() every 16 samples is smooth enough for a
    // sweep and far cheaper than one per sample.
    constexpr int controlInterval = 16;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLadderFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::cutoff, versionHint }, "Cutoff",
        makeLogRange (20.0f, 20000.0f, 1000.0f), 12000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::slope, versionHint }, "Slope",
        juce::StringArray { "12 dB/oct", "24 dB/oct" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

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
    slopeParameter     = apvts.getRawParameterValue (ParamIDs::slope);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLadderFilterAudioProcessor::~MyFirstLadderFilterAudioProcessor() = default;

//==============================================================================
void MyFirstLadderFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedCutoff.reset (sampleRate, 0.02);
    smoothedCutoff.setCurrentAndTargetValue (juce::jmax (20.0f, cutoffParameter->load()));

    smoothedResonance.reset (sampleRate, 0.02);
    smoothedResonance.setCurrentAndTargetValue (resonanceParameter->load());

    smoothedDrive.reset (sampleRate, 0.02);
    smoothedDrive.setCurrentAndTargetValue (driveParameter->load());

    smoothedOutput.reset (sampleRate, 0.02);
    smoothedOutput.setCurrentAndTargetValue (outputParameter->load());

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() / 100.0f);

    resetLadder();
}

void MyFirstLadderFilterAudioProcessor::releaseResources()
{
}

void MyFirstLadderFilterAudioProcessor::resetLadder() noexcept
{
    for (auto& channel : ladder)
    {
        channel.stages.fill (0.0f);
        channel.lastOutput = 0.0f;
    }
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
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    smoothedCutoff.setTargetValue (juce::jmax (20.0f, cutoffParameter->load()));
    smoothedResonance.setTargetValue (resonanceParameter->load());
    smoothedDrive.setTargetValue (driveParameter->load());
    smoothedOutput.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() / 100.0f);

    // Choice index 0 is the two-pole (12 dB/oct) slope, index 1 the four-pole.
    const auto poles = slopeParameter->load() > 0.5f ? 4 : 2;
    const auto processedChannels = juce::jmin (numChannels, (int) ladder.size());

    float g = 0.0f;
    float feedback = 0.0f;
    float driveGain = 1.0f;
    float outputGain = 1.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto cutoffHz = smoothedCutoff.getNextValue();
        const auto resonance = smoothedResonance.getNextValue();
        const auto driveDb = smoothedDrive.getNextValue();
        const auto outputDb = smoothedOutput.getNextValue();
        const auto mix = smoothedMix.getNextValue();

        if (sample % controlInterval == 0)
        {
            const auto clamped = std::clamp ((double) cutoffHz, 20.0, sampleRate * 0.49);
            g = (float) std::tan (juce::MathConstants<double>::pi * clamped / sampleRate);
            feedback = juce::jlimit (0.0f, 1.0f, resonance / 100.0f) * maxFeedback;
            driveGain = juce::Decibels::decibelsToGain (driveDb);
            outputGain = juce::Decibels::decibelsToGain (outputDb);
        }

        const auto G = g / (1.0f + g);

        // A ladder loses passband level as resonance rises; scaling by (1 + k)
        // restores unity so the knob does not double as a volume control.
        const auto compensation = 1.0f + feedback;

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            auto& state = ladder[(size_t) channel];
            const auto dry = buffer.getSample (channel, sample);

            // tanh is the transistor stage: it saturates the drive and bounds
            // the feedback loop when the resonance pushes it to self-oscillate.
            auto y = std::tanh (driveGain * dry - feedback * state.lastOutput);

            for (int stage = 0; stage < poles; ++stage)
            {
                const auto v = (y - state.stages[(size_t) stage]) * G;
                y = v + state.stages[(size_t) stage];
                state.stages[(size_t) stage] = y + v;
            }

            state.lastOutput = y;

            const auto wet = y * compensation * outputGain;
            buffer.setSample (channel, sample, dry + mix * (wet - dry));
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
