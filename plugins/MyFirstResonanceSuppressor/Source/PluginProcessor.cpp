#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstResonanceSuppressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 9.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstResonanceSuppressorAudioProcessor::MyFirstResonanceSuppressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter      = apvts.getRawParameterValue (ParamIDs::amount);
    depthParameter       = apvts.getRawParameterValue (ParamIDs::depth);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    speedParameter       = apvts.getRawParameterValue (ParamIDs::speed);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstResonanceSuppressorAudioProcessor::~MyFirstResonanceSuppressorAudioProcessor() = default;

//==============================================================================
void MyFirstResonanceSuppressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWet.reset (sampleRate, smoothingSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    suppressor.prepare (sampleRate, getTotalNumOutputChannels());
    suppressor.setParameters (amountParameter->load() * 0.01f,
                              depthParameter->load(),
                              sensitivityParameter->load(),
                              speedParameter->load() * 0.01f);

    reductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstResonanceSuppressorAudioProcessor::releaseResources()
{
}

bool MyFirstResonanceSuppressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstResonanceSuppressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstResonanceSuppressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstResonanceSuppressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                                bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    suppressor.setParameters (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f),
                              depthParameter->load(),
                              sensitivityParameter->load(),
                              juce::jlimit (0.0f, 1.0f, speedParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    auto* left  = buffer.getWritePointer (0);
    auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();

        const auto dryLeft  = left[sample];
        const auto dryRight = right != nullptr ? right[sample] : 0.0f;

        float processed[2] = { dryLeft, dryRight };
        float* frames[2] = { &processed[0], &processed[1] };

        suppressor.processSample (frames, right != nullptr ? 2 : 1);

        left[sample] = wet * processed[0] + (1.0f - wet) * dryLeft;

        if (right != nullptr)
            right[sample] = wet * processed[1] + (1.0f - wet) * dryRight;
    }

    reductionDb.store (suppressor.getMaxReductionDb(), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstResonanceSuppressorAudioProcessor::createEditor()
{
    return new MyFirstResonanceSuppressorAudioProcessorEditor (*this);
}

bool MyFirstResonanceSuppressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstResonanceSuppressorAudioProcessor::getName() const
{
    return "MyFirstResonanceSuppressor";
}

bool MyFirstResonanceSuppressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstResonanceSuppressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstResonanceSuppressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstResonanceSuppressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstResonanceSuppressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstResonanceSuppressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstResonanceSuppressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstResonanceSuppressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstResonanceSuppressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstResonanceSuppressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstResonanceSuppressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstResonanceSuppressorAudioProcessor();
}
