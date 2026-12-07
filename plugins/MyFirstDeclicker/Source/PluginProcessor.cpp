#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }
    juce::String formatSamples (int value, int) { return juce::String (value) + " smp"; }
    juce::String formatPercent (float value, int) { return juce::String (value, 1) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeclickerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { 2.0f, 30.0f, 0.1f }, 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamIDs::maxLength, versionHint }, "Max Length",
        1, waives::declicker::ClickRepairer::maxRepairLength, 8,
        juce::AudioParameterIntAttributes().withLabel ("samples")
            .withStringFromValueFunction (formatSamples)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDeclickerAudioProcessor::MyFirstDeclickerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    maxLengthParameter = apvts.getRawParameterValue (ParamIDs::maxLength);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDeclickerAudioProcessor::~MyFirstDeclickerAudioProcessor() = default;

//==============================================================================
void MyFirstDeclickerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    repairer.prepare (juce::jmax (2, getTotalNumOutputChannels()));
    repairer.setThresholdDb (thresholdParameter->load());
    repairer.setMaxLength ((int) std::lround (maxLengthParameter->load()));

    // The detector needs the samples after the damage, so the plugin is always
    // late by the same fixed amount.
    setLatencySamples (waives::declicker::ClickRepairer::latencySamples);
}

void MyFirstDeclickerAudioProcessor::releaseResources()
{
}

bool MyFirstDeclickerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDeclickerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDeclickerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDeclickerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    repairer.setThresholdDb (thresholdParameter->load());
    repairer.setMaxLength ((int) std::lround (maxLengthParameter->load()));

    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    auto* const* channelData = buffer.getArrayOfWritePointers();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        repairer.processFrame (channelData, numChannels, sample, mix, wet);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeclickerAudioProcessor::createEditor()
{
    return new MyFirstDeclickerAudioProcessorEditor (*this);
}

bool MyFirstDeclickerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDeclickerAudioProcessor::getName() const
{
    return "MyFirstDeclicker";
}

bool MyFirstDeclickerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDeclickerAudioProcessor::producesMidi() const { return false; }
bool MyFirstDeclickerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDeclickerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDeclickerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDeclickerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDeclickerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDeclickerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDeclickerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDeclickerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDeclickerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeclickerAudioProcessor();
}
