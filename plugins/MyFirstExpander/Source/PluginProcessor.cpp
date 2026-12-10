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

    juce::String formatDecibels (float value, int)     { return juce::String (value, 1) + " dB"; }
    juce::String formatRatio (float value, int)        { return juce::String (value, 1) + " : 1"; }
    juce::String formatMilliseconds (float value, int) { return juce::String (value, 1) + " ms"; }
    juce::String formatPercent (float value, int)      { return juce::String (value, 0) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstExpanderAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        makeLogRange (1.0f, 10.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel (": 1")
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 60.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 5.0f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 2000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstExpanderAudioProcessor::MyFirstExpanderAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    rangeParameter     = apvts.getRawParameterValue (ParamIDs::range);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstExpanderAudioProcessor::~MyFirstExpanderAudioProcessor() = default;

//==============================================================================
void MyFirstExpanderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    expander.prepare (sampleRate);
    gainReductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstExpanderAudioProcessor::releaseResources()
{
}

bool MyFirstExpanderAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstExpanderAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstExpanderAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstExpanderAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    waives::expander::Settings settings;
    settings.thresholdDb = thresholdParameter->load();
    settings.ratio       = ratioParameter->load();
    settings.rangeDb     = rangeParameter->load();
    settings.attackMs    = attackParameter->load();
    settings.releaseMs   = releaseParameter->load();
    settings.kneeDb      = kneeParameter->load();
    expander.setSettings (settings);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto canLink = numChannels > 1;
    auto blockReduction = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedMix.getNextValue();

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = canLink ? buffer.getSample (1, sample) : dryLeft;

        const auto envelope = expander.detect (dryLeft, dryRight);
        const auto gain     = expander.processGain (envelope);

        blockReduction = std::max (blockReduction, expander.getGainReductionDb());

        buffer.setSample (0, sample, wet * (dryLeft * gain) + (1.0f - wet) * dryLeft);

        if (canLink)
            buffer.setSample (1, sample, wet * (dryRight * gain) + (1.0f - wet) * dryRight);
    }

    if (blockReduction > 0.0f)
        waives::dsp::updatePeak (gainReductionDb, blockReduction);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstExpanderAudioProcessor::createEditor()
{
    return new MyFirstExpanderAudioProcessorEditor (*this);
}

bool MyFirstExpanderAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstExpanderAudioProcessor::getName() const
{
    return "MyFirstExpander";
}

bool MyFirstExpanderAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstExpanderAudioProcessor::producesMidi() const { return false; }
bool MyFirstExpanderAudioProcessor::isMidiEffect() const { return false; }
double MyFirstExpanderAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstExpanderAudioProcessor::getNumPrograms() { return 1; }
int MyFirstExpanderAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstExpanderAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstExpanderAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstExpanderAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstExpanderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstExpanderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstExpanderAudioProcessor();
}
