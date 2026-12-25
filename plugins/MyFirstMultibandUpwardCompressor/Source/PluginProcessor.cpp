#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int decimals)
    {
        return juce::String (db, decimals) + " dB";
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 1 : 0) + " ms";
    }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 1000.0f)
            return juce::String (hertz / 1000.0f, 2) + " kHz";

        return juce::String (hertz, 0) + " Hz";
    }

    // clap-validator's param-conversions round-trips text through the value, so
    // the kHz labels have to parse back to hertz.
    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    juce::String formatRatio (float ratio, int)
    {
        if (ratio <= 1.0001f)
            return "1.0 : 1 (off)";

        return juce::String (ratio, 1) + " : 1";
    }

    constexpr double rampSeconds = 0.02;

    // Butterworth Q for each of the two sections that make up a 4th-order
    // Linkwitz-Riley edge.
    constexpr double butterworthQ = 0.7071067811865476;

    // Upward compression would otherwise chase the noise floor all the way up:
    // a -120 dB floor at 10:1 is more than 80 dB of gain. The ceiling keeps the
    // plugin usable with real material.
    constexpr float maxBoostDb = 40.0f;

    // Smooths the computed gain so moving a control does not step.
    constexpr float gainSmoothingSeconds = 0.002f;

    constexpr float silenceFloor = 1.0e-6f;   // -120 dBFS

    // Bands this far down are leakage from the crossover or plain silence, not
    // material: lifting them only amplifies the noise floor.
    constexpr float boostFloorDb = -90.0f;

    // A band this far below the loudest one carries under 2 % of the signal.
    // At 60 Hz the mid branch of a 180 Hz crossover sits 38 dB down, and lifting
    // that residue would only pump the mid meter with bass.
    constexpr float relativeFloorDb = 35.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandUpwardCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        juce::NormalisableRange<float> { 40.0f, 800.0f, 1.0f }, 180.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        juce::NormalisableRange<float> { 800.0f, 16000.0f, 10.0f }, 3000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        juce::NormalisableRange<float> { 1.0f, 200.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        juce::NormalisableRange<float> { 20.0f, 1000.0f, 1.0f }, 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([](float percent, int)
                                          {
                                              return juce::String (percent, 1) + " %";
                                          })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandUpwardCompressorAudioProcessor::MyFirstMultibandUpwardCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    thresholdParameter     = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter         = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter        = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandUpwardCompressorAudioProcessor::~MyFirstMultibandUpwardCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandUpwardCompressorAudioProcessor::updateCrossoverCoefficients (double sampleRate) noexcept
{
    // The bands must stay ordered: a high corner below the low corner would
    // make the mid band negative width.
    const auto lowFrequency  = juce::jlimit (40.0f, 800.0f, lowCrossoverParameter->load());
    const auto highFrequency = juce::jlimit (lowFrequency * 1.25f, 16000.0f,
                                             highCrossoverParameter->load());

    if (juce::exactlyEqual (sampleRate, lastCrossoverSampleRate)
        && juce::exactlyEqual (lowFrequency, lastLowCrossoverHz)
        && juce::exactlyEqual (highFrequency, lastHighCrossoverHz))
        return;

    const auto lowCoefficients      = waives::dsp::lowPass (sampleRate, (double) lowFrequency, butterworthQ);
    const auto highSideCoefficients = waives::dsp::highPass (sampleRate, (double) lowFrequency, butterworthQ);
    const auto midCoefficients      = waives::dsp::lowPass (sampleRate, (double) highFrequency, butterworthQ);
    const auto highCoefficients     = waives::dsp::highPass (sampleRate, (double) highFrequency, butterworthQ);

    for (auto& split : splits)
    {
        split.lowPass.first.setCoefficients (lowCoefficients);
        split.lowPass.second.setCoefficients (lowCoefficients);

        split.highSide.first.setCoefficients (highSideCoefficients);
        split.highSide.second.setCoefficients (highSideCoefficients);

        split.midPass.first.setCoefficients (midCoefficients);
        split.midPass.second.setCoefficients (midCoefficients);

        split.highPass.first.setCoefficients (highCoefficients);
        split.highPass.second.setCoefficients (highCoefficients);
    }

    lastCrossoverSampleRate = sampleRate;
    lastLowCrossoverHz      = lowFrequency;
    lastHighCrossoverHz     = highFrequency;
}

void MyFirstMultibandUpwardCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& split : splits)
        split.reset();

    updateCrossoverCoefficients (sampleRate);

    envelopes.fill (0.0f);
    gainsDb.fill (0.0f);

    lowBoostDb.store (0.0f, std::memory_order_relaxed);
    midBoostDb.store (0.0f, std::memory_order_relaxed);
    highBoostDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstMultibandUpwardCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandUpwardCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandUpwardCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandUpwardCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandUpwardCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                                      bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    updateCrossoverCoefficients (sampleRate);

    const auto threshold = thresholdParameter->load();
    const auto ratio     = std::max (1.0f, ratioParameter->load());
    const auto slope     = 1.0f - 1.0f / ratio;

    const auto attackSeconds  = std::max (0.001f, attackParameter->load() * 0.001f);
    const auto releaseSeconds = std::max (0.02f, releaseParameter->load() * 0.001f);
    const auto attackCoefficient  = 1.0f - (float) std::exp (-1.0 / ((double) attackSeconds * sampleRate));
    const auto releaseCoefficient = 1.0f - (float) std::exp (-1.0 / ((double) releaseSeconds * sampleRate));
    const auto gainCoefficient    = 1.0f - (float) std::exp (-1.0 / ((double) gainSmoothingSeconds * sampleRate));

    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto activeChannels = std::min (numChannels, maxChannels);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        std::array<float, maxChannels> low {};
        std::array<float, maxChannels> mid {};
        std::array<float, maxChannels> high {};
        std::array<float, 3> peak {};

        for (int channel = 0; channel < activeChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);

            float lowSample = 0.0f, midSample = 0.0f, highSample = 0.0f;
            splits[(size_t) channel].process (input, lowSample, midSample, highSample);

            low[(size_t) channel]  = lowSample;
            mid[(size_t) channel]  = midSample;
            high[(size_t) channel] = highSample;

            peak[0] = juce::jmax (peak[0], std::abs (lowSample));
            peak[1] = juce::jmax (peak[1], std::abs (midSample));
            peak[2] = juce::jmax (peak[2], std::abs (highSample));
        }

        std::array<float, 3> levelDb {};

        for (size_t band = 0; band < levelDb.size(); ++band)
        {
            // Priming an empty envelope with the measured peak keeps the first
            // block of a loud signal from being lifted as if it were silence.
            const auto coefficient = envelopes[band] <= 0.0f
                                         ? 1.0f
                                         : (peak[band] > envelopes[band] ? attackCoefficient
                                                                         : releaseCoefficient);
            envelopes[band] += (peak[band] - envelopes[band]) * coefficient;

            levelDb[band] = 20.0f * std::log10 (juce::jmax (envelopes[band], silenceFloor));
        }

        const auto loudestLevelDb = juce::jmax (levelDb[0], levelDb[1], levelDb[2]);

        std::array<float, 3> bandGain {};

        for (size_t band = 0; band < bandGain.size(); ++band)
        {
            auto targetGainDb = 0.0f;

            if (levelDb[band] < threshold
                && levelDb[band] > boostFloorDb
                && levelDb[band] > loudestLevelDb - relativeFloorDb)
                targetGainDb = std::min ((threshold - levelDb[band]) * slope, maxBoostDb);

            gainsDb[band] += (targetGainDb - gainsDb[band]) * gainCoefficient;

            bandGain[band] = std::pow (10.0f, gainsDb[band] * 0.05f);
        }

        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        for (int channel = 0; channel < activeChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            const auto wetSample = (low[(size_t) channel]  * bandGain[0]
                                    + mid[(size_t) channel]  * bandGain[1]
                                    + high[(size_t) channel] * bandGain[2]) * outputGain;

            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));
        }
    }

    lowBoostDb.store (gainsDb[0], std::memory_order_relaxed);
    midBoostDb.store (gainsDb[1], std::memory_order_relaxed);
    highBoostDb.store (gainsDb[2], std::memory_order_relaxed);
}

float MyFirstMultibandUpwardCompressorAudioProcessor::getCurrentBoostDb (int band) const noexcept
{
    switch (band)
    {
        case 0:  return lowBoostDb.load (std::memory_order_relaxed);
        case 1:  return midBoostDb.load (std::memory_order_relaxed);
        case 2:  return highBoostDb.load (std::memory_order_relaxed);
        default: break;
    }

    return 0.0f;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandUpwardCompressorAudioProcessor::createEditor()
{
    return new MyFirstMultibandUpwardCompressorAudioProcessorEditor (*this);
}

bool MyFirstMultibandUpwardCompressorAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstMultibandUpwardCompressorAudioProcessor::getName() const
{
    return "MyFirstMultibandUpwardCompressor";
}

bool MyFirstMultibandUpwardCompressorAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstMultibandUpwardCompressorAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstMultibandUpwardCompressorAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstMultibandUpwardCompressorAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstMultibandUpwardCompressorAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstMultibandUpwardCompressorAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstMultibandUpwardCompressorAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstMultibandUpwardCompressorAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstMultibandUpwardCompressorAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstMultibandUpwardCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandUpwardCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandUpwardCompressorAudioProcessor();
}
