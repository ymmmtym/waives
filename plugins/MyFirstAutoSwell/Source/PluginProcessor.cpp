#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 0) + " ms"; }

    constexpr double rampSeconds = 0.02;

    // Detector time constants. The attack is fast enough to catch a pluck; the
    // release keeps the gate open between the cycles of a waveform and through
    // short gaps, so the swell does not stutter.
    constexpr double detectorAttackSeconds  = 0.002;
    constexpr double detectorReleaseSeconds = 0.040;

    // How fast the swell gain falls back to zero once the input closes the
    // gate. Short, so a following note can swell again from silence.
    constexpr double gateReleaseSeconds = 0.060;

    // Hysteresis: the gate opens at the threshold and closes 6 dB below it, so
    // a signal hovering around the threshold does not chatter.
    constexpr float closeHysteresis = 0.5f;

    float onePoleCoefficient (double sampleRate, double seconds) noexcept
    {
        return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate)));
    }

    // The swell curve: 0 % rises quickly, 50 % is linear, 100 % hangs back and
    // then rushes in. Exponents below 1 bow the ramp up, above 1 bow it down.
    float curveExponent (float curvePercent) noexcept
    {
        const auto curve = juce::jlimit (0.0f, 1.0f, curvePercent * 0.01f);

        return curve <= 0.5f
                   ? juce::jmap (curve, 0.0f, 0.5f, 0.5f, 1.0f)
                   : juce::jmap (curve, 0.5f, 1.0f, 1.0f, 4.0f);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoSwellAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::swell, versionHint }, "Swell",
        juce::NormalisableRange<float> { 10.0f, 2000.0f, 1.0f, 0.4f }, 300.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::curve, versionHint }, "Curve",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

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

MyFirstAutoSwellAudioProcessor::MyFirstAutoSwellAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    swellParameter     = apvts.getRawParameterValue (ParamIDs::swell);
    curveParameter     = apvts.getRawParameterValue (ParamIDs::curve);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoSwellAudioProcessor::~MyFirstAutoSwellAudioProcessor() = default;

//==============================================================================
void MyFirstAutoSwellAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    envelopeAttackCoefficient  = onePoleCoefficient (sampleRate, detectorAttackSeconds);
    envelopeReleaseCoefficient = onePoleCoefficient (sampleRate, detectorReleaseSeconds);

    envelope  = 0.0f;
    gateOpen  = false;
    swellRamp = 0.0f;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedCurve.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved while bypassed starts silent rather than ramping down
    // from the wet signal on the first block.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedCurve.setCurrentAndTargetValue (curveExponent (curveParameter->load()));

    swellGainPeak.store (0.0f, std::memory_order_relaxed);
}

void MyFirstAutoSwellAudioProcessor::releaseResources()
{
}

bool MyFirstAutoSwellAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAutoSwellAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoSwellAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAutoSwellAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    const auto thresholdLinear = juce::Decibels::decibelsToGain (thresholdParameter->load());
    const auto lowThreshold    = thresholdLinear * closeHysteresis;

    // Time to climb from 0 to 1 after the gate opens. Floored so a tiny value
    // cannot produce an infinite increment.
    const auto swellSeconds  = juce::jmax (0.001f, swellParameter->load() * 0.001f);
    const auto riseIncrement = 1.0f / (swellSeconds * (float) sampleRate);
    const auto fallIncrement = 1.0f / ((float) gateReleaseSeconds * (float) sampleRate);
    smoothedCurve.setTargetValue (curveExponent (curveParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    auto peakGain = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: both channels share one gain, so a swell
        // never pulls the stereo image apart.
        auto peakInput = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            peakInput = juce::jmax (peakInput, std::abs (buffer.getSample (channel, sample)));

        const auto detectorCoefficient = peakInput > envelope
                                             ? envelopeAttackCoefficient
                                             : envelopeReleaseCoefficient;
        envelope += detectorCoefficient * (peakInput - envelope);

        if (envelope >= thresholdLinear)
            gateOpen = true;
        else if (envelope <= lowThreshold)
            gateOpen = false;

        swellRamp = gateOpen
                        ? juce::jmin (1.0f, swellRamp + riseIncrement)
                        : juce::jmax (0.0f, swellRamp - fallIncrement);

        const auto swellGain  = std::pow (swellRamp, smoothedCurve.getNextValue());
        const auto wet        = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry       = buffer.getSample (channel, sample);
            const auto processed = dry * swellGain * outputGain;

            buffer.setSample (channel, sample, processed * wet + dry * (1.0f - wet));
        }

        peakGain = juce::jmax (peakGain, swellGain);
    }

    publishSwellGain (peakGain);
}

void MyFirstAutoSwellAudioProcessor::publishSwellGain (float gain) noexcept
{
    auto current = swellGainPeak.load (std::memory_order_relaxed);

    while (gain > current
           && ! swellGainPeak.compare_exchange_weak (current, gain,
                                                     std::memory_order_relaxed))
    {
    }
}

float MyFirstAutoSwellAudioProcessor::getSwellGain() const noexcept
{
    return swellGainPeak.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoSwellAudioProcessor::createEditor()
{
    return new MyFirstAutoSwellAudioProcessorEditor (*this);
}

bool MyFirstAutoSwellAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAutoSwellAudioProcessor::getName() const
{
    return "MyFirstAutoSwell";
}

bool MyFirstAutoSwellAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAutoSwellAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoSwellAudioProcessor::isMidiEffect() const { return false; }
double MyFirstAutoSwellAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAutoSwellAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoSwellAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoSwellAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoSwellAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAutoSwellAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoSwellAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAutoSwellAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoSwellAudioProcessor();
}
