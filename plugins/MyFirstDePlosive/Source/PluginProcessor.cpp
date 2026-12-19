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

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float milliseconds, int) { return juce::String (milliseconds, 0) + " ms"; }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDePlosiveAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (60.0f, 300.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 500.0f, 120.0f), 120.0f,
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

MyFirstDePlosiveAudioProcessor::MyFirstDePlosiveAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    amountParameter    = apvts.getRawParameterValue (ParamIDs::amount);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDePlosiveAudioProcessor::~MyFirstDePlosiveAudioProcessor() = default;

//==============================================================================
void MyFirstDePlosiveAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedFrequency.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());

    const auto bypassed = bypassParameter->load() > 0.5f;
    const auto mix = juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassed ? 0.0f : mix);

    dePlosive.prepare (sampleRate);
    dePlosive.setParameters (frequencyParameter->load(), thresholdParameter->load(),
                             amountParameter->load() * 0.01f, releaseParameter->load());
}

void MyFirstDePlosiveAudioProcessor::releaseResources()
{
}

bool MyFirstDePlosiveAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDePlosiveAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDePlosiveAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDePlosiveAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto threshold = thresholdParameter->load();
    const auto amount = juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f);
    const auto releaseMs = releaseParameter->load();
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto mix = juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedWet.setTargetValue (bypassed ? 0.0f : mix);

    const auto hasRight = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto frequency = smoothedFrequency.getNextValue();

        if (sample % retuneInterval == 0)
            dePlosive.setParameters (frequency, threshold, amount, releaseMs);

        const auto wet = smoothedWet.getNextValue();
        const auto dryLeft = buffer.getSample (0, sample);
        const auto dryRight = hasRight ? buffer.getSample (1, sample) : dryLeft;

        auto processedLeft = dryLeft;
        auto processedRight = dryRight;
        dePlosive.process (processedLeft, processedRight);

        buffer.setSample (0, sample, wet * processedLeft + (1.0f - wet) * dryLeft);

        if (hasRight)
            buffer.setSample (1, sample, wet * processedRight + (1.0f - wet) * dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDePlosiveAudioProcessor::createEditor()
{
    return new MyFirstDePlosiveAudioProcessorEditor (*this);
}

bool MyFirstDePlosiveAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDePlosiveAudioProcessor::getName() const
{
    return "MyFirstDePlosive";
}

bool MyFirstDePlosiveAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDePlosiveAudioProcessor::producesMidi() const { return false; }
bool MyFirstDePlosiveAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDePlosiveAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDePlosiveAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDePlosiveAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDePlosiveAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDePlosiveAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDePlosiveAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDePlosiveAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDePlosiveAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDePlosiveAudioProcessor();
}
