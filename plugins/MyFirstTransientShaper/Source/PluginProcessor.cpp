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

    // Below this RMS the envelopes are treated as silence, so the shaper does
    // not amplify the noise floor while the signal has already stopped.
    constexpr float silenceFloor = 1.0e-4f;

    // The fast follower averages the signal power over this window. Short
    // enough to see a hit, long enough that a sustained tone reads the same on
    // both followers (otherwise a steady sine would look like an attack).
    constexpr double fastEnvelopeSeconds = 0.008;

    // The shaping gain is smoothed over this window so a detector crossing the
    // silence floor cannot step the gain in one sample.
    constexpr double gainSmoothingSeconds = 0.001;

    constexpr float minimumDetectSeconds = 1.0e-3f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTransientShaperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sustain, versionHint }, "Sustain",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::detect, versionHint }, "Detect",
        makeLogRange (5.0f, 200.0f, 40.0f), 40.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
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

MyFirstTransientShaperAudioProcessor::MyFirstTransientShaperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    attackParameter  = apvts.getRawParameterValue (ParamIDs::attack);
    sustainParameter = apvts.getRawParameterValue (ParamIDs::sustain);
    detectParameter  = apvts.getRawParameterValue (ParamIDs::detect);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTransientShaperAudioProcessor::~MyFirstTransientShaperAudioProcessor() = default;

//==============================================================================
void MyFirstTransientShaperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    fastEnvelope = 0.0f;
    slowEnvelope = 0.0f;
    shapingGain = 1.0f;
    shapingGainPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstTransientShaperAudioProcessor::releaseResources()
{
}

bool MyFirstTransientShaperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTransientShaperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTransientShaperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                            bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto attackDb  = attackParameter->load();
    const auto sustainDb = sustainParameter->load();
    const auto detectSec = juce::jmax (minimumDetectSeconds, detectParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // One-pole coefficients for the power followers and the gain smoother,
    // recalculated per block and never per sample.
    const auto fastCoefficient = (float) (1.0 - std::exp (-1.0 / (fastEnvelopeSeconds * sampleRate)));
    const auto slowCoefficient = (float) (1.0 - std::exp (-1.0 / (detectSec * sampleRate)));
    const auto gainSmoothingCoefficient =
        (float) std::exp (-1.0 / (gainSmoothingSeconds * sampleRate));

    float peakShapingDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel drives both, so the
        // image does not shift when only one side is transient.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        // Both followers smooth the signal power, so a steady tone settles to
        // the same value on each and reads as neither an attack nor a decay.
        const auto power = detector * detector;
        fastEnvelope += fastCoefficient * (power - fastEnvelope);
        slowEnvelope += slowCoefficient * (power - slowEnvelope);

        // Positive while the attack is ahead of the body, negative while the
        // body outlasts the attack (a decay).
        auto transient = 0.0f;

        const auto fastLevel = std::sqrt (fastEnvelope);
        const auto slowLevel = std::sqrt (slowEnvelope);

        if (slowLevel > silenceFloor)
            transient = std::clamp ((fastLevel - slowLevel) / slowLevel, -1.0f, 1.0f);

        const auto shapingDb = transient >= 0.0f ? attackDb * transient
                                                 : sustainDb * -transient;
        const auto targetGain = juce::Decibels::decibelsToGain (shapingDb);

        shapingGain = gainSmoothingCoefficient * shapingGain
                      + (1.0f - gainSmoothingCoefficient) * targetGain;

        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // The shaper reports no latency, so the dry side is sample-aligned and
        // mix and bypass need no delay line.
        const auto gain = shapingGain * outputGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakShapingDb = juce::jmax (peakShapingDb,
                                    std::abs (juce::Decibels::gainToDecibels (shapingGain, -120.0f)));
    }

    waives::dsp::updatePeak (shapingGainPeakDb, peakShapingDb);
}

float MyFirstTransientShaperAudioProcessor::getShapingGainDb() const noexcept
{
    return shapingGainPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTransientShaperAudioProcessor::createEditor()
{
    return new MyFirstTransientShaperAudioProcessorEditor (*this);
}

bool MyFirstTransientShaperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTransientShaperAudioProcessor::getName() const
{
    return "MyFirstTransientShaper";
}

bool MyFirstTransientShaperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTransientShaperAudioProcessor::producesMidi() const { return false; }
bool MyFirstTransientShaperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTransientShaperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTransientShaperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTransientShaperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTransientShaperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTransientShaperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTransientShaperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTransientShaperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTransientShaperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTransientShaperAudioProcessor();
}
