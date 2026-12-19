#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int)
    {
        return juce::String (percent, 1) + " %";
    }

    juce::String formatSweep (float percent, int)
    {
        if (std::abs (percent) < 0.05f)
            return "Off";

        return (percent < 0.0f ? "LP " : "HP ") + juce::String (std::abs (percent), 1) + " %";
    }

    juce::String formatDecibels (float decibels, int)
    {
        return juce::String (decibels, 1) + " dB";
    }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;

    juce::NormalisableRange<float> makeSweepRange()
    {
        // Symmetric travel around the transparent centre.
        return { -100.0f, 100.0f, 0.1f };
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDJFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sweep, versionHint }, "Sweep",
        makeSweepRange(), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatSweep)
            .withValueFromStringFunction ([] (const juce::String& text)
            {
                const auto lower = text.toLowerCase();
                // The text starts with the "LP" / "HP" prefix, so getFloatValue()
                // would read 0; keep only the numeric part.
                const auto numeric = text.retainCharacters ("0123456789.-");
                const auto value = numeric.getFloatValue();
                const auto magnitude = juce::jlimit (0.0f, 100.0f, std::abs (value));

                if (lower.contains ("hp"))
                    return magnitude;

                if (lower.contains ("lp") || lower.contains ("off"))
                    return -magnitude;

                return juce::jlimit (-100.0f, 100.0f, value);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::slope, versionHint }, "Slope",
        juce::StringArray { "12 dB/oct", "24 dB/oct" }, 1));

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

MyFirstDJFilterAudioProcessor::MyFirstDJFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sweepParameter     = apvts.getRawParameterValue (ParamIDs::sweep);
    resonanceParameter = apvts.getRawParameterValue (ParamIDs::resonance);
    slopeParameter     = apvts.getRawParameterValue (ParamIDs::slope);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDJFilterAudioProcessor::~MyFirstDJFilterAudioProcessor() = default;

//==============================================================================
void MyFirstDJFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedSweep.reset (sampleRate, smoothingSeconds);
    smoothedResonance.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);
    smoothedGain.reset (sampleRate, smoothingSeconds);

    smoothedSweep.setCurrentAndTargetValue (sweepParameter->load() * 0.01f);
    smoothedResonance.setCurrentAndTargetValue (resonanceParameter->load() * 0.01f);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
    smoothedGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    filter.prepare (sampleRate);
    filter.setParameters ((double) smoothedSweep.getCurrentValue(),
                          (double) smoothedResonance.getCurrentValue(),
                          slopeParameter->load() > 0.5f);
}

void MyFirstDJFilterAudioProcessor::releaseResources()
{
}

bool MyFirstDJFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDJFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDJFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDJFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto steep = slopeParameter->load() > 0.5f;
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedSweep.setTargetValue (juce::jlimit (-1.0f, 1.0f, sweepParameter->load() * 0.01f));
    smoothedResonance.setTargetValue (juce::jlimit (0.0f, 1.0f, resonanceParameter->load() * 0.01f));
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);
    smoothedGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto sweep = smoothedSweep.getNextValue();
        const auto resonance = smoothedResonance.getNextValue();

        if (sample % retuneInterval == 0)
            filter.setParameters ((double) sweep, (double) resonance, steep);

        // Bypass is a wet fade rather than a branch, so the parameter change
        // cannot click and a fully dry frame is bit-exact.
        const auto wet = smoothedMix.skip (1) * smoothedWet.skip (1);
        const auto gain = smoothedGain.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = filter.processSample (channel, dry);

            buffer.setSample (channel, sample, (dry + wet * (filtered - dry)) * gain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDJFilterAudioProcessor::createEditor()
{
    return new MyFirstDJFilterAudioProcessorEditor (*this);
}

bool MyFirstDJFilterAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstDJFilterAudioProcessor::getName() const
{
    return "MyFirstDJFilter";
}

bool MyFirstDJFilterAudioProcessor::acceptsMidi() const       { return false; }
bool MyFirstDJFilterAudioProcessor::producesMidi() const      { return false; }
bool MyFirstDJFilterAudioProcessor::isMidiEffect() const      { return false; }
double MyFirstDJFilterAudioProcessor::getTailLengthSeconds() const { return 0.05; }

int MyFirstDJFilterAudioProcessor::getNumPrograms()            { return 1; }
int MyFirstDJFilterAudioProcessor::getCurrentProgram()         { return 0; }
void MyFirstDJFilterAudioProcessor::setCurrentProgram (int)    {}
const juce::String MyFirstDJFilterAudioProcessor::getProgramName (int) { return {}; }
void MyFirstDJFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDJFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstDJFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDJFilterAudioProcessor();
}
