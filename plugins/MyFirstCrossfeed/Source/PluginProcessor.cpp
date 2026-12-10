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

    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }
    juce::String formatHertz (float value, int)
    {
        return juce::String (value, value < 1000.0f ? 0 : 1) + " Hz";
    }
    juce::String formatMilliseconds (float value, int) { return juce::String (value, 2) + " ms"; }

    constexpr double smoothingSeconds = 0.02;
    constexpr int coefficientInterval = 32;
    constexpr float maximumDelayMilliseconds = 1.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCrossfeedAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::cutoff, versionHint }, "Cutoff",
        makeLogRange (300.0f, 2000.0f, 700.0f), 700.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::delay, versionHint }, "Delay",
        juce::NormalisableRange<float> { 0.0f, maximumDelayMilliseconds, 0.01f }, 0.3f,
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

MyFirstCrossfeedAudioProcessor::MyFirstCrossfeedAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = apvts.getRawParameterValue (ParamIDs::amount);
    cutoffParameter = apvts.getRawParameterValue (ParamIDs::cutoff);
    delayParameter  = apvts.getRawParameterValue (ParamIDs::delay);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCrossfeedAudioProcessor::~MyFirstCrossfeedAudioProcessor() = default;

//==============================================================================
void MyFirstCrossfeedAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    for (auto* smoothed : { &smoothedAmount, &smoothedCutoff, &smoothedMix, &smoothedWet })
        smoothed->reset (sampleRate, smoothingSeconds);

    smoothedAmount.setCurrentAndTargetValue (amountParameter->load() * 0.01f);
    smoothedCutoff.setCurrentAndTargetValue (cutoffParameter->load());
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    crossfeed.prepare (sampleRate, maximumDelayMilliseconds);
    crossfeed.setCutoff (cutoffParameter->load());
    crossfeed.setDelay (delayParameter->load());
}

void MyFirstCrossfeedAudioProcessor::releaseResources()
{
}

bool MyFirstCrossfeedAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCrossfeedAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCrossfeedAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCrossfeedAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();

    if (numSamples <= 0 || currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    // Crossfeed needs a pair of channels; a mono buffer has nothing to leak.
    if (buffer.getNumChannels() < 2)
        return;

    smoothedAmount.setTargetValue (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));
    smoothedCutoff.setTargetValue (cutoffParameter->load());
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setTargetValue (forceBypass || bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    crossfeed.setDelay (delayParameter->load());

    auto* left  = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    auto samplesUntilRetune = 0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto amount = smoothedAmount.getNextValue();
        const auto cutoff = smoothedCutoff.getNextValue();
        const auto mix    = smoothedMix.getNextValue();
        const auto wet    = smoothedWet.getNextValue();

        // Retuning costs two trig calls, so it is thinned out like every other
        // filter in this repository.
        if (--samplesUntilRetune <= 0)
        {
            crossfeed.setCutoff (cutoff);
            samplesUntilRetune = coefficientInterval;
        }

        const auto dryLeft  = left[sample];
        const auto dryRight = right[sample];

        float processedLeft  = dryLeft;
        float processedRight = dryRight;
        crossfeed.process (dryLeft, dryRight, amount, processedLeft, processedRight);

        const auto mixedLeft  = dryLeft  + mix * (processedLeft  - dryLeft);
        const auto mixedRight = dryRight + mix * (processedRight - dryRight);

        left[sample]  = dryLeft  + wet * (mixedLeft  - dryLeft);
        right[sample] = dryRight + wet * (mixedRight - dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCrossfeedAudioProcessor::createEditor()
{
    return new MyFirstCrossfeedAudioProcessorEditor (*this);
}

bool MyFirstCrossfeedAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCrossfeedAudioProcessor::getName() const
{
    return "MyFirstCrossfeed";
}

bool MyFirstCrossfeedAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCrossfeedAudioProcessor::producesMidi() const { return false; }
bool MyFirstCrossfeedAudioProcessor::isMidiEffect() const { return false; }
double MyFirstCrossfeedAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCrossfeedAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCrossfeedAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCrossfeedAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCrossfeedAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCrossfeedAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCrossfeedAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCrossfeedAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCrossfeedAudioProcessor();
}
