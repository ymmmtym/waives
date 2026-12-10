#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeSkewedRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 1 : 0) + " ms";
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 1) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    juce::String formatSemitones (float semitones, int)
    {
        const auto rounded = (int) std::lround (semitones);
        return (rounded > 0 ? juce::String ("+") : juce::String())
               + juce::String (rounded) + " st";
    }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGranularAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Size",
        makeSkewedRange (10.0f, 300.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::density, versionHint }, "Density",
        makeSkewedRange (1.0f, 60.0f, 12.0f), 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::pitch, versionHint }, "Pitch",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")
            .withStringFromValueFunction (formatSemitones)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstGranularAudioProcessor::MyFirstGranularAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sizeParameter    = apvts.getRawParameterValue (ParamIDs::size);
    densityParameter = apvts.getRawParameterValue (ParamIDs::density);
    pitchParameter   = apvts.getRawParameterValue (ParamIDs::pitch);
    spreadParameter  = apvts.getRawParameterValue (ParamIDs::spread);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstGranularAudioProcessor::~MyFirstGranularAudioProcessor() = default;

//==============================================================================
void MyFirstGranularAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    const auto channels = juce::jmax (1, getTotalNumOutputChannels());
    engine.prepare (sampleRate, channels);
    wetBuffer.setSize (channels, juce::jmax (16, samplesPerBlock));
}

void MyFirstGranularAudioProcessor::releaseResources()
{
}

bool MyFirstGranularAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstGranularAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstGranularAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstGranularAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto chunkSize = wetBuffer.getNumSamples();

    if (chunkSize <= 0 || wetBuffer.getNumChannels() < numChannels)
        return;

    engine.setParameters (sizeParameter->load(),
                          densityParameter->load(),
                          pitchParameter->load(),
                          spreadParameter->load() * 0.01f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    // The host may hand over a block longer than the one prepareToPlay()
    // reserved, so the grain cloud is rendered in fixed chunks.
    for (int start = 0; start < numSamples; start += chunkSize)
    {
        const auto length = juce::jmin (chunkSize, numSamples - start);

        engine.process (buffer, start, length, wetBuffer);

        for (int sample = 0; sample < length; ++sample)
        {
            const auto mix = smoothedMix.getNextValue();

            for (int channel = 0; channel < numChannels; ++channel)
            {
                auto* output = buffer.getWritePointer (channel, start);
                output[sample] += mix * (wetBuffer.getSample (channel, sample)
                                         - output[sample]);
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGranularAudioProcessor::createEditor()
{
    return new MyFirstGranularAudioProcessorEditor (*this);
}

bool MyFirstGranularAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGranularAudioProcessor::getName() const
{
    return "MyFirstGranular";
}

bool MyFirstGranularAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGranularAudioProcessor::producesMidi() const { return false; }
bool MyFirstGranularAudioProcessor::isMidiEffect() const { return false; }
double MyFirstGranularAudioProcessor::getTailLengthSeconds() const { return 2.0; }

//==============================================================================
int MyFirstGranularAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGranularAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGranularAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGranularAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGranularAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGranularAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGranularAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGranularAudioProcessor();
}
