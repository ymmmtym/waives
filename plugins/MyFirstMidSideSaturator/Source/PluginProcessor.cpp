#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideSaturatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    // 0 dB is the default on both drives: a fresh instance is transparent.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midDrive, versionHint }, "Mid Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sideDrive, versionHint }, "Side Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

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

MyFirstMidSideSaturatorAudioProcessor::MyFirstMidSideSaturatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midDriveParameter  = apvts.getRawParameterValue (ParamIDs::midDrive);
    sideDriveParameter = apvts.getRawParameterValue (ParamIDs::sideDrive);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideSaturatorAudioProcessor::~MyFirstMidSideSaturatorAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto* smoother : { &smoothedMidDrive, &smoothedSideDrive, &smoothedMix,
                            &smoothedOutput, &smoothedWet })
        smoother->reset (sampleRate, smoothingSeconds);

    smoothedMidDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load(), -120.0f));
    smoothedSideDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (sideDriveParameter->load(), -120.0f));
    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load(), -120.0f));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    saturator.prepare (sampleRate);
    saturator.reset();
}

void MyFirstMidSideSaturatorAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideSaturatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideSaturatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideSaturatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedMidDrive.setTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load(), -120.0f));
    smoothedSideDrive.setTargetValue (
        juce::Decibels::decibelsToGain (sideDriveParameter->load(), -120.0f));
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutput.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load(), -120.0f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // A mono buffer has no side signal, so only the mid drive can act on it.
    const auto isStereo = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto midDrive  = smoothedMidDrive.getNextValue();
        const auto sideDrive = smoothedSideDrive.getNextValue();
        const auto mix       = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();
        const auto wet       = smoothedWet.getNextValue();

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = isStereo ? buffer.getSample (1, sample) : dryLeft;

        const auto shaped = saturator.processSample (dryLeft, dryRight, midDrive, sideDrive, mix);

        const auto outLeft  = wet * shaped.left * outputGain + (1.0f - wet) * dryLeft;
        const auto outRight = wet * shaped.right * outputGain + (1.0f - wet) * dryRight;

        buffer.setSample (0, sample, outLeft);

        if (isStereo)
            buffer.setSample (1, sample, outRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideSaturatorAudioProcessor::createEditor()
{
    return new MyFirstMidSideSaturatorAudioProcessorEditor (*this);
}

bool MyFirstMidSideSaturatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideSaturatorAudioProcessor::getName() const
{
    return "MyFirstMidSideSaturator";
}

bool MyFirstMidSideSaturatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideSaturatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideSaturatorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMidSideSaturatorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMidSideSaturatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideSaturatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideSaturatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideSaturatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideSaturatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideSaturatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideSaturatorAudioProcessor();
}
