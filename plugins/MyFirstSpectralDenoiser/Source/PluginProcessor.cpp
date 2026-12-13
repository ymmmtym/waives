#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }
    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralDenoiserAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 70.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::smoothing, versionHint }, "Smoothing",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::learn, versionHint }, "Learn Noise", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralDenoiserAudioProcessor::MyFirstSpectralDenoiserAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter      = apvts.getRawParameterValue (ParamIDs::amount);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    smoothingParameter   = apvts.getRawParameterValue (ParamIDs::smoothing);
    mixParameter         = apvts.getRawParameterValue (ParamIDs::mix);
    learnParameter       = apvts.getRawParameterValue (ParamIDs::learn);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralDenoiserAudioProcessor::~MyFirstSpectralDenoiserAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralDenoiserAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto numChannels = juce::jmax (1, getTotalNumOutputChannels());

    spectralDenoiser.prepare (sampleRate, numChannels);
    spectralDenoiser.setParameters (amountParameter->load(),
                                    sensitivityParameter->load(),
                                    smoothingParameter->load());

    setLatencySamples (spectralDenoiser.getLatencySamples());

    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstSpectralDenoiserAudioProcessor::releaseResources()
{
}

bool MyFirstSpectralDenoiserAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpectralDenoiserAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralDenoiserAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralDenoiserAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    spectralDenoiser.setParameters (amountParameter->load(),
                                    sensitivityParameter->load(),
                                    smoothingParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    if (profileResetRequested.exchange (false, std::memory_order_relaxed))
        spectralDenoiser.clearNoiseProfile();

    spectralDenoiser.setLearning (! bypassed && learnParameter->load() > 0.5f);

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
                              spectralDenoiser.processSample (channel, input, mix));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralDenoiserAudioProcessor::createEditor()
{
    return new MyFirstSpectralDenoiserAudioProcessorEditor (*this);
}

bool MyFirstSpectralDenoiserAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralDenoiserAudioProcessor::getName() const
{
    return "MyFirstSpectralDenoiser";
}

bool MyFirstSpectralDenoiserAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralDenoiserAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralDenoiserAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralDenoiserAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectralDenoiserAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralDenoiserAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralDenoiserAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralDenoiserAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralDenoiserAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralDenoiserAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralDenoiserAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralDenoiserAudioProcessor();
}
