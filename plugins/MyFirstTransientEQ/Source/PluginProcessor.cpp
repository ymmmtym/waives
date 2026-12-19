#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    float parsePercent (const juce::String& text)
    {
        return text.retainCharacters ("0123456789.-").getFloatValue();
    }

    // The detector is smoothed first, so the waveform's own ripple (a sine has
    // peaks and zero crossings, not transients) does not read as a transient.
    constexpr double preSmoothingMs = 5.0;

    // The fast follower has to catch an attack, the slow one has to ignore it.
    constexpr double fastAttackMs  = 0.5;
    constexpr double fastReleaseMs = 25.0;

    // Split 0 % .. 100 % moves the slow follower's attack across this range.
    constexpr double slowAttackMinMs = 5.0;
    constexpr double slowAttackMaxMs = 200.0;

    // Smoothing the reported split keeps the gain from chattering per sample.
    constexpr double splitSmoothingSeconds = 0.002;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTransientEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::transient, versionHint }, "Transient",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tonal, versionHint }, "Tonal",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::split, versionHint }, "Split",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTransientEQAudioProcessor::MyFirstTransientEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    transientParameter = apvts.getRawParameterValue (ParamIDs::transient);
    tonalParameter     = apvts.getRawParameterValue (ParamIDs::tonal);
    splitParameter     = apvts.getRawParameterValue (ParamIDs::split);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTransientEQAudioProcessor::~MyFirstTransientEQAudioProcessor() = default;

//==============================================================================
void MyFirstTransientEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedTransientDb.reset (sampleRate, 0.02);
    smoothedTransientDb.setCurrentAndTargetValue (transientParameter->load());

    smoothedTonalDb.reset (sampleRate, 0.02);
    smoothedTonalDb.setCurrentAndTargetValue (tonalParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f,
                                                              mixParameter->load() * 0.01f));

    preFollower.setTimes (sampleRate, preSmoothingMs, preSmoothingMs);
    preFollower.reset();

    fastFollower.setTimes (sampleRate, fastAttackMs, fastReleaseMs);
    fastFollower.reset();

    lastSplitPercent = -1.0f;
    updateSlowTimes (splitParameter->load());

    splitSmoothingCoeff = (float) std::exp (-1.0 / (sampleRate * splitSmoothingSeconds));
    smoothedSplit = 0.0f;
    transientAmount.store (0.0f, std::memory_order_relaxed);
}

void MyFirstTransientEQAudioProcessor::releaseResources()
{
}

void MyFirstTransientEQAudioProcessor::updateSlowTimes (float splitPercent) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    lastSplitPercent = splitPercent;

    const auto amount = (double) juce::jlimit (0.0f, 100.0f, splitPercent) / 100.0;
    const auto attackMs = slowAttackMinMs
                          * std::pow (slowAttackMaxMs / slowAttackMinMs, amount);

    slowFollower.setTimes (sampleRate, attackMs, attackMs * 4.0);
}

bool MyFirstTransientEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTransientEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTransientEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTransientEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto split = splitParameter->load();

    if (std::abs (split - lastSplitPercent) > 0.01f)
        updateSlowTimes (split);

    smoothedTransientDb.setTargetValue (transientParameter->load());
    smoothedTonalDb.setTargetValue (tonalParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f
                                         : juce::jlimit (0.0f, 1.0f,
                                                         mixParameter->load() * 0.01f));

    const auto processedChannels = juce::jmin (numChannels, 2);
    float peakAmount = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // A linked detector keeps the transient / tonal balance identical on
        // both channels, so the stereo image does not move.
        float detector = 0.0f;

        for (int channel = 0; channel < processedChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        const auto smoothed = preFollower.process (detector);

        const auto fast = fastFollower.process (smoothed);
        const auto slow = slowFollower.process (smoothed);

        const auto target = fast > 1.0e-6f
                                ? juce::jlimit (0.0f, 1.0f, (fast - slow) / fast)
                                : 0.0f;

        smoothedSplit = target + splitSmoothingCoeff * (smoothedSplit - target);
        peakAmount = juce::jmax (peakAmount, smoothedSplit);

        const auto transientGain = juce::Decibels::decibelsToGain (
            smoothedTransientDb.getNextValue());
        const auto tonalGain = juce::Decibels::decibelsToGain (smoothedTonalDb.getNextValue());
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        // tonal + split * (transient - tonal) collapses to a single exact
        // multiplication when both gains match, so 0 dB / 0 dB passes the input
        // through bit-exactly.
        const auto gain = tonalGain + smoothedSplit * (transientGain - tonalGain);

        // The buffer already holds the dry signal, so an exact unity gain needs
        // no arithmetic. The smoothed gains land a hair off 1.0 on some
        // toolchains even at 0 dB, and that breaks the bit-exact pass-through.
        if (std::abs (gain - 1.0f) < 1.0e-5f && std::abs (outputGain - 1.0f) < 1.0e-5f)
            continue;

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto processed = dry * gain * outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }

    transientAmount.store (peakAmount, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTransientEQAudioProcessor::createEditor()
{
    return new MyFirstTransientEQAudioProcessorEditor (*this);
}

bool MyFirstTransientEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTransientEQAudioProcessor::getName() const
{
    return "MyFirstTransientEQ";
}

bool MyFirstTransientEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTransientEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstTransientEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTransientEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTransientEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTransientEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTransientEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTransientEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTransientEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTransientEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTransientEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTransientEQAudioProcessor();
}
