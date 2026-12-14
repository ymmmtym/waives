#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int versionHint = 1;
    constexpr double smoothingSeconds = 0.02;

    // Retuning costs a few trig calls, so it runs every 32 samples instead of
    // every sample; at 48 kHz that is under a millisecond.
    constexpr int retuneInterval = 32;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatQ (float q, int) { return juce::String (q, 2); }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstNotchFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 20000.0f, 1000.0f), 1000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::q, versionHint }, "Q",
        makeLogRange (0.1f, 20.0f, 4.0f), 4.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstNotchFilterAudioProcessor::MyFirstNotchFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    qParameter         = apvts.getRawParameterValue (ParamIDs::q);
    depthParameter     = apvts.getRawParameterValue (ParamIDs::depth);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstNotchFilterAudioProcessor::~MyFirstNotchFilterAudioProcessor() = default;

//==============================================================================
void MyFirstNotchFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedFrequency.reset (sampleRate, smoothingSeconds);
    smoothedQ.reset (sampleRate, smoothingSeconds);
    smoothedDepth.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    smoothedQ.setCurrentAndTargetValue (qParameter->load());
    smoothedDepth.setCurrentAndTargetValue (depthParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    engine.prepare (2);
    engine.setCoefficients (waives::dsp::notch (sampleRate,
                                                frequencyParameter->load(),
                                                qParameter->load()));
}

void MyFirstNotchFilterAudioProcessor::releaseResources()
{
}

bool MyFirstNotchFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstNotchFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstNotchFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstNotchFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedQ.setTargetValue (qParameter->load());
    smoothedDepth.setTargetValue (juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto frequency = smoothedFrequency.getNextValue();
        const auto q = smoothedQ.getNextValue();
        const auto depth = smoothedDepth.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        if (sample % retuneInterval == 0)
            engine.setCoefficients (waives::dsp::notch (sampleRate, frequency, q));

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto notched = engine.processChannel (channel, dry);

            // Depth blends the notch against the dry signal, so 0 % is an
            // exact pass-through and 100 % is the full notch.
            const auto effected = dry + depth * (notched - dry);
            buffer.setSample (channel, sample, wet * effected + (1.0f - wet) * dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstNotchFilterAudioProcessor::createEditor()
{
    return new MyFirstNotchFilterAudioProcessorEditor (*this);
}

bool MyFirstNotchFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstNotchFilterAudioProcessor::getName() const
{
    return "MyFirstNotchFilter";
}

bool MyFirstNotchFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstNotchFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstNotchFilterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstNotchFilterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstNotchFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstNotchFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstNotchFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstNotchFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstNotchFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstNotchFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstNotchFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstNotchFilterAudioProcessor();
}
