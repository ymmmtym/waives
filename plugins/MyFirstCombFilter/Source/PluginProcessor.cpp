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

    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, hertz < 100.0f ? 1 : 0) + " Hz";
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr float minimumFrequency = 20.0f;
    constexpr float maximumFrequency = 2000.0f;

    // The damping control sweeps the one-pole corner between these two.
    constexpr double dampingTopHz    = 18000.0;
    constexpr double dampingBottomHz = 300.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCombFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (minimumFrequency, maximumFrequency, 200.0f), 220.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 95.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::polarity, versionHint }, "Polarity",
        juce::StringArray { "Normal", "Invert" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstCombFilterAudioProcessor::MyFirstCombFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    feedbackParameter  = apvts.getRawParameterValue (ParamIDs::feedback);
    dampingParameter   = apvts.getRawParameterValue (ParamIDs::damping);
    polarityParameter  = apvts.getRawParameterValue (ParamIDs::polarity);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCombFilterAudioProcessor::~MyFirstCombFilterAudioProcessor() = default;

//==============================================================================
float MyFirstCombFilterAudioProcessor::dampingCoefficient (float amount, double sampleRate) noexcept
{
    const auto damped = juce::jlimit (0.0f, 1.0f, amount);

    if (damped <= 0.0f || sampleRate <= 0.0)
        return 1.0f;

    const auto cutoff = dampingTopHz * std::pow (dampingBottomHz / dampingTopHz, (double) damped);
    const auto coefficient = 1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                             * std::min (cutoff, sampleRate * 0.45) / sampleRate);

    return (float) juce::jlimit (0.001, 1.0, coefficient);
}

void MyFirstCombFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto channels = juce::jmax (1, getTotalNumOutputChannels());

    // Room for the longest period the frequency range can ask for (20 Hz).
    const auto capacity = (int) std::ceil (juce::jmax (1.0, sampleRate) / (double) minimumFrequency) + 8;
    delayLine.prepare (channels, capacity);

    dampingState.assign ((size_t) channels, 0.0f);

    constexpr double rampSeconds = 0.02;

    smoothedDelaySamples.reset (sampleRate, rampSeconds);
    smoothedFeedback.reset (sampleRate, rampSeconds);
    smoothedDamping.reset (sampleRate, rampSeconds);
    smoothedPolarity.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedDelaySamples.setCurrentAndTargetValue (
        (float) juce::jlimit (2.0, (double) capacity - 2.0,
                              juce::jmax (1.0, sampleRate) / (double) frequencyParameter->load()));
    smoothedFeedback.setCurrentAndTargetValue (feedbackParameter->load() * 0.01f);
    smoothedDamping.setCurrentAndTargetValue (dampingCoefficient (dampingParameter->load() * 0.01f, sampleRate));
    smoothedPolarity.setCurrentAndTargetValue (polarityParameter->load() > 0.5f ? -1.0f : 1.0f);
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
}

void MyFirstCombFilterAudioProcessor::releaseResources()
{
}

bool MyFirstCombFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCombFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCombFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCombFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedWet.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedFeedback.setTargetValue (juce::jlimit (0.0f, 0.95f, feedbackParameter->load() * 0.01f));
    smoothedDamping.setTargetValue (dampingCoefficient (dampingParameter->load() * 0.01f, sampleRate));
    smoothedPolarity.setTargetValue (polarityParameter->load() > 0.5f ? -1.0f : 1.0f);

    // The period of the tuned frequency: a peak on every multiple of it.
    smoothedDelaySamples.setTargetValue (
        (float) juce::jlimit (2.0, (double) delayLine.getCapacity() - 2.0,
                              sampleRate / (double) juce::jmax (1.0f, frequencyParameter->load())));

    const auto usableChannels = juce::jmin (numChannels, (int) dampingState.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet        = smoothedWet.getNextValue();
        const auto feedback   = smoothedFeedback.getNextValue();
        const auto damping    = smoothedDamping.getNextValue();
        const auto polarity   = smoothedPolarity.getNextValue();
        const auto delaySamples = smoothedDelaySamples.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        for (int channel = 0; channel < usableChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            auto delayed = delayLine.read (channel, delaySamples);

            // One-pole low pass inside the loop: as damping rises the tail
            // loses its highs and the resonances get rounder. A coefficient of
            // 1 is skipped entirely so 0 % stays bit-transparent.
            auto& state = dampingState[(size_t) channel];

            if (damping < 0.99999f)
            {
                state += damping * (delayed - state);
                delayed = state;
            }
            else
            {
                state = delayed;
            }

            // Feedforward tap plus a feedback loop that writes back into the
            // same line: H = (1 + z^-D) / (1 - fb z^-D) for Normal polarity.
            // The write clamp only guards against a hot input; |fb| < 1 keeps
            // the loop stable on its own.
            const auto combed = dry + polarity * delayed;
            delayLine.write (channel, std::clamp (dry + polarity * feedback * delayed, -8.0f, 8.0f));

            buffer.setSample (channel, sample, dry * (1.0f - wet) + combed * wet * outputGain);
        }

        delayLine.advance();
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCombFilterAudioProcessor::createEditor()
{
    return new MyFirstCombFilterAudioProcessorEditor (*this);
}

bool MyFirstCombFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCombFilterAudioProcessor::getName() const
{
    return "MyFirstCombFilter";
}

bool MyFirstCombFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCombFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstCombFilterAudioProcessor::isMidiEffect() const { return false; }

// The feedback loop keeps ringing after the input stops; the longest period is
// 50 ms at the bottom of the frequency range.
double MyFirstCombFilterAudioProcessor::getTailLengthSeconds() const { return 1.0; }

//==============================================================================
int MyFirstCombFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCombFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCombFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCombFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCombFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCombFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCombFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCombFilterAudioProcessor();
}
