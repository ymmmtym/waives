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

    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }
    juce::String formatRatio (float value, int) { return juce::String (value, 1) + " : 1"; }
    juce::String formatMilliseconds (float value, int) { return juce::String (value, 0) + " ms"; }
    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 20.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes().withLabel (":1")
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 200.0f, 15.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 2000.0f, 200.0f), 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralCompressorAudioProcessor::MyFirstSpectralCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralCompressorAudioProcessor::~MyFirstSpectralCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto numChannels = juce::jmax (1, getTotalNumOutputChannels());

    spectralCompressor.prepare (sampleRate, numChannels);
    spectralCompressor.setParameters (thresholdParameter->load(),
                                      ratioParameter->load(),
                                      attackParameter->load(),
                                      releaseParameter->load());

    setLatencySamples (spectralCompressor.getLatencySamples());

    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstSpectralCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstSpectralCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpectralCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                               bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    spectralCompressor.setParameters (thresholdParameter->load(),
                                      ratioParameter->load(),
                                      attackParameter->load(),
                                      releaseParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto targetMix = bypassed ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedMix.setTargetValue (targetMix);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            buffer.setSample (channel, sample,
                              spectralCompressor.processSample (channel, input, mix));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralCompressorAudioProcessor::createEditor()
{
    return new MyFirstSpectralCompressorAudioProcessorEditor (*this);
}

bool MyFirstSpectralCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralCompressorAudioProcessor::getName() const
{
    return "MyFirstSpectralCompressor";
}

bool MyFirstSpectralCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectralCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralCompressorAudioProcessor();
}
