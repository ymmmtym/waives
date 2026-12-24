#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr double rampSeconds = 0.02;
    constexpr float gainSmoothingSeconds = 0.002f;
    constexpr float silenceFloor = 1.0e-6f;   // -120 dBFS
    constexpr double butterworthQ = 0.7071067811865476;

    juce::String formatHertz (float hz, int)
    {
        if (hz >= 1000.0f)
            return juce::String (hz / 1000.0f, 2) + " kHz";

        return juce::String (hz, 0) + " Hz";
    }

    juce::String formatDecibels (float db, int decimals)
    {
        return juce::String (db, decimals) + " dB";
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 1 : 0) + " ms";
    }

    juce::String formatRatio (float ratio, int)
    {
        return juce::String (ratio, 1) + " : 1";
    }

    float parseNumber (const juce::String& text)
    {
        auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("dB"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("ms"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWith (" : 1"))
            return trimmed.dropLastCharacters (4).getFloatValue();

        if (trimmed.endsWith ("%"))
            return trimmed.dropLastCharacters (1).getFloatValue();

        return trimmed.getFloatValue();
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandExpanderAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        juce::NormalisableRange<float> { 20.0f, 1000.0f, 1.0f, 0.4f }, 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        juce::NormalisableRange<float> { 500.0f, 20000.0f, 1.0f, 0.4f }, 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 60.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        juce::NormalisableRange<float> { 1.0f, 200.0f, 0.1f }, 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        juce::NormalisableRange<float> { 20.0f, 1000.0f, 1.0f }, 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([](float percent, int)
                                          {
                                              return juce::String (percent, 1) + " %";
                                          })
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandExpanderAudioProcessor::MyFirstMultibandExpanderAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    thresholdParameter     = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter         = apvts.getRawParameterValue (ParamIDs::ratio);
    rangeParameter         = apvts.getRawParameterValue (ParamIDs::range);
    attackParameter        = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandExpanderAudioProcessor::~MyFirstMultibandExpanderAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandExpanderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto& channelFilters : lowCrossoverFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    for (auto& channelFilters : highCrossoverFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    bandEnvelope.fill (0.0f);
    bandGainDb.fill (0.0f);

    for (auto& gain : currentBandGainDb)
        gain.store (0.0f, std::memory_order_relaxed);

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstMultibandExpanderAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandExpanderAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandExpanderAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandExpanderAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandExpanderAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                              bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    // The two crossovers must stay ordered even when the host jumps one of
    // them past the other during automation.
    const auto lowParameter  = lowCrossoverParameter->load();
    const auto highParameter = highCrossoverParameter->load();
    const auto lowFrequency  = std::max (20.0f, std::min (lowParameter, highParameter * 0.9f));
    const auto highFrequency = std::max (highParameter, lowFrequency * 1.1f);

    const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, lowFrequency, butterworthQ);
    const auto highCoefficients = waives::dsp::lowPass (sampleRate, highFrequency, butterworthQ);

    for (int channel = 0; channel < numChannels; ++channel)
    {
        for (int stage = 0; stage < 2; ++stage)
        {
            lowCrossoverFilters[(size_t) channel][(size_t) stage].setCoefficients (lowCoefficients);
            highCrossoverFilters[(size_t) channel][(size_t) stage].setCoefficients (highCoefficients);
        }
    }

    const auto threshold    = thresholdParameter->load();
    const auto ratio        = std::max (1.0f, ratioParameter->load());
    const auto slope        = ratio - 1.0f;
    const auto maxReduction = std::max (0.0f, rangeParameter->load());

    const auto attackSeconds  = std::max (0.001f, attackParameter->load() * 0.001f);
    const auto releaseSeconds = std::max (0.02f, releaseParameter->load() * 0.001f);
    const auto attackCoefficient  = 1.0f - (float) std::exp (-1.0 / ((double) attackSeconds * sampleRate));
    const auto releaseCoefficient = 1.0f - (float) std::exp (-1.0 / ((double) releaseSeconds * sampleRate));
    const auto gainCoefficient    = 1.0f - (float) std::exp (-1.0 / ((double) gainSmoothingSeconds * sampleRate));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    std::array<std::array<float, numBands>, maxChannels> bandSignal {};
    std::array<float, numBands> bandPeak {};
    std::array<float, numBands> bandGain {};

    for (int sample = 0; sample < numSamples; ++sample)
    {
        bandPeak.fill (0.0f);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            const auto lowStageOne  = lowCrossoverFilters[(size_t) channel][0].processSample (dry);
            const auto lowSignal    = lowCrossoverFilters[(size_t) channel][1].processSample (lowStageOne);
            const auto highStageOne = highCrossoverFilters[(size_t) channel][0].processSample (dry);
            const auto highLowPass  = highCrossoverFilters[(size_t) channel][1].processSample (highStageOne);

            bandSignal[(size_t) channel][0] = lowSignal;
            bandSignal[(size_t) channel][1] = highLowPass - lowSignal;
            bandSignal[(size_t) channel][2] = dry - highLowPass;

            for (int band = 0; band < numBands; ++band)
                bandPeak[(size_t) band] = std::max (bandPeak[(size_t) band],
                                                    std::abs (bandSignal[(size_t) channel][(size_t) band]));
        }

        // One detector per band across all channels keeps the stereo image
        // intact: a loud left channel must not expand a quiet right one.
        for (int band = 0; band < numBands; ++band)
        {
            const auto index = (size_t) band;
            const auto coefficient = bandPeak[index] > bandEnvelope[index]
                                         ? attackCoefficient
                                         : releaseCoefficient;

            bandEnvelope[index] += (bandPeak[index] - bandEnvelope[index]) * coefficient;

            const auto levelDb = 20.0f * std::log10 (std::max (bandEnvelope[index], silenceFloor));

            auto targetGainDb = 0.0f;

            if (levelDb < threshold)
                targetGainDb = std::max ((levelDb - threshold) * slope, -maxReduction);

            bandGainDb[index] += (targetGainDb - bandGainDb[index]) * gainCoefficient;
            bandGain[index] = std::pow (10.0f, bandGainDb[index] * 0.05f);
        }

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            auto wetSample = dry;

            for (int band = 0; band < numBands; ++band)
            {
                const auto index = (size_t) band;
                wetSample += (bandGain[index] - 1.0f) * bandSignal[(size_t) channel][index];
            }

            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));
        }
    }

    for (int band = 0; band < numBands; ++band)
        currentBandGainDb[(size_t) band].store (bandGainDb[(size_t) band],
                                                std::memory_order_relaxed);
}

//==============================================================================
float MyFirstMultibandExpanderAudioProcessor::getBandGainDb (int band) const noexcept
{
    if (band < 0 || band >= numBands)
        return 0.0f;

    return currentBandGainDb[(size_t) band].load (std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandExpanderAudioProcessor::createEditor()
{
    return new MyFirstMultibandExpanderAudioProcessorEditor (*this);
}

bool MyFirstMultibandExpanderAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstMultibandExpanderAudioProcessor::getName() const
{
    return "MyFirstMultibandExpander";
}

bool MyFirstMultibandExpanderAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstMultibandExpanderAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstMultibandExpanderAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstMultibandExpanderAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstMultibandExpanderAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstMultibandExpanderAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstMultibandExpanderAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstMultibandExpanderAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstMultibandExpanderAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstMultibandExpanderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandExpanderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandExpanderAudioProcessor();
}
