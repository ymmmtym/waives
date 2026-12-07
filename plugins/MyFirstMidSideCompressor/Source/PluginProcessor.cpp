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
    juce::String formatRatio (float value, int)    { return juce::String (value, 1) + ":1"; }
    juce::String formatMilliseconds (float value, int)
    {
        return juce::String (value, value < 10.0f ? 1 : 0) + " ms";
    }
    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto thresholdAttributes = []
    {
        return juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels);
    };

    const auto ratioAttributes = []
    {
        return juce::AudioParameterFloatAttributes().withLabel (":1")
            .withStringFromValueFunction (formatRatio);
    };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midThreshold, versionHint }, "Mid threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f, thresholdAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midRatio, versionHint }, "Mid ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 2.0f, ratioAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sideThreshold, versionHint }, "Side threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f, thresholdAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sideRatio, versionHint }, "Side ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 2.0f, ratioAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 100.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 1000.0f, 200.0f), 150.0f,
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

MyFirstMidSideCompressorAudioProcessor::MyFirstMidSideCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midThresholdParameter  = apvts.getRawParameterValue (ParamIDs::midThreshold);
    midRatioParameter      = apvts.getRawParameterValue (ParamIDs::midRatio);
    sideThresholdParameter = apvts.getRawParameterValue (ParamIDs::sideThreshold);
    sideRatioParameter     = apvts.getRawParameterValue (ParamIDs::sideRatio);
    attackParameter        = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideCompressorAudioProcessor::~MyFirstMidSideCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto* smoothed : { &smoothedMidThreshold, &smoothedMidRatio,
                            &smoothedSideThreshold, &smoothedSideRatio,
                            &smoothedMix, &smoothedWet })
        smoothed->reset (sampleRate, smoothingSeconds);

    smoothedMidThreshold.setCurrentAndTargetValue (midThresholdParameter->load());
    smoothedMidRatio.setCurrentAndTargetValue (midRatioParameter->load());
    smoothedSideThreshold.setCurrentAndTargetValue (sideThresholdParameter->load());
    smoothedSideRatio.setCurrentAndTargetValue (sideRatioParameter->load());
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    midCompressor.prepare (sampleRate);
    sideCompressor.prepare (sampleRate);
}

void MyFirstMidSideCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMidSideCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedMidThreshold.setTargetValue (midThresholdParameter->load());
    smoothedMidRatio.setTargetValue (midRatioParameter->load());
    smoothedSideThreshold.setTargetValue (sideThresholdParameter->load());
    smoothedSideRatio.setTargetValue (sideRatioParameter->load());
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    midCompressor.setTimeConstants (attackParameter->load(), releaseParameter->load());
    sideCompressor.setTimeConstants (attackParameter->load(), releaseParameter->load());

    const auto stereo = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        midCompressor.setCurve (smoothedMidThreshold.getNextValue(),
                                smoothedMidRatio.getNextValue());
        sideCompressor.setCurve (smoothedSideThreshold.getNextValue(),
                                 smoothedSideRatio.getNextValue());

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = stereo ? buffer.getSample (1, sample) : dryLeft;

        const auto mid  = 0.5f * (dryLeft + dryRight);
        const auto side = 0.5f * (dryLeft - dryRight);

        const auto wetMid  = mid * midCompressor.gainFor (mid);
        const auto wetSide = side * sideCompressor.gainFor (side);

        // A mono buffer has no side signal, so only the centre is compressed.
        const auto processedLeft  = wetMid + wetSide;
        const auto processedRight = wetMid - wetSide;

        const auto mix = smoothedMix.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        const auto outLeft  = dryLeft  + mix * (processedLeft  - dryLeft);
        const auto outRight = dryRight + mix * (processedRight - dryRight);

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (stereo)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideCompressorAudioProcessor::createEditor()
{
    return new MyFirstMidSideCompressorAudioProcessorEditor (*this);
}

bool MyFirstMidSideCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideCompressorAudioProcessor::getName() const
{
    return "MyFirstMidSideCompressor";
}

bool MyFirstMidSideCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMidSideCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMidSideCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideCompressorAudioProcessor();
}
