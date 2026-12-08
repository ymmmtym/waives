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

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 1000.0f)
            return juce::String (hertz / 1000.0f, hertz < 10000.0f ? 2 : 1) + " kHz";

        return juce::String (hertz, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    constexpr double rampSeconds = 0.02;

    // Coefficients are recomputed every 32 samples instead of per sample: the
    // crossover smoothers move slowly enough that this is inaudible, and it
    // keeps four biquad designs off the inner loop.
    constexpr int retuneInterval = 32;

    // Below this the shaper is skipped entirely, so 0 dB is a true bypass of the
    // band and the three bands still sum back to the dry signal.
    constexpr float driveOffGain = 1.0005f;   // 0.004 dB

    inline float saturate (float sample, float driveGain) noexcept
    {
        return driveGain > driveOffGain ? std::tanh (driveGain * sample) : sample;
    }

    juce::NormalisableRange<float> makeFrequencyRange (float minimum, float centre, float maximum)
    {
        juce::NormalisableRange<float> range (minimum, maximum, 1.0f);
        range.setSkewForCentre (centre);
        return range;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandSaturatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowDrive, versionHint }, "Low Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midDrive, versionHint }, "Mid Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highDrive, versionHint }, "High Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low / Mid",
        makeFrequencyRange (40.0f, 200.0f, 1000.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "Mid / High",
        makeFrequencyRange (800.0f, 2500.0f, 12000.0f), 2500.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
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

MyFirstMultibandSaturatorAudioProcessor::MyFirstMultibandSaturatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowDriveParameter      = apvts.getRawParameterValue (ParamIDs::lowDrive);
    midDriveParameter      = apvts.getRawParameterValue (ParamIDs::midDrive);
    highDriveParameter     = apvts.getRawParameterValue (ParamIDs::highDrive);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandSaturatorAudioProcessor::~MyFirstMultibandSaturatorAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto* smoother : { &smoothedLowDrive, &smoothedMidDrive, &smoothedHighDrive,
                            &smoothedLowCrossover, &smoothedHighCrossover,
                            &smoothedOutputGain, &smoothedWet })
        smoother->reset (sampleRate, rampSeconds);

    // Starting at the current parameter values means a session restored with the
    // plugin engaged plays at the stored settings from the first block instead of
    // ramping in from a default.
    const auto bypassed = bypassParameter->load() > 0.5f;

    smoothedLowDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (lowDriveParameter->load()));
    smoothedMidDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load()));
    smoothedHighDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (highDriveParameter->load()));

    const auto lowCrossover = lowCrossoverParameter->load();
    smoothedLowCrossover.setCurrentAndTargetValue (lowCrossover);
    smoothedHighCrossover.setCurrentAndTargetValue (
        juce::jmax (highCrossoverParameter->load(), lowCrossover * 1.5f));

    smoothedWet.setCurrentAndTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        bypassed ? 1.0f : juce::Decibels::decibelsToGain (outputParameter->load()));

    lowCrossoverFilters.reset();
    midCrossoverFilters.reset();
    updateFilterCoefficients();
}

void MyFirstMultibandSaturatorAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandSaturatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessor::updateFilterCoefficients() noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    constexpr double butterworthQ = 0.7071067811865476;   // LR4 = two of these

    const auto low = juce::jlimit (20.0f, (float) sampleRate * 0.4f,
                                   smoothedLowCrossover.getCurrentValue());
    const auto high = juce::jmax (low * 1.2f,
                                  juce::jmin ((float) sampleRate * 0.45f,
                                              smoothedHighCrossover.getCurrentValue()));

    lowCrossoverFilters.setCoefficients (
        waives::dsp::lowPass (sampleRate, (double) low, butterworthQ));
    midCrossoverFilters.setCoefficients (
        waives::dsp::lowPass (sampleRate, (double) high, butterworthQ));
}

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandSaturatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandSaturatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                               bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    // Bypass fades the wet path out and the trim back to unity, so the dry
    // signal passes at its original level no matter where the trim sits.
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (
        bypassed ? 1.0f : juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto lowCrossover = lowCrossoverParameter->load();
    smoothedLowCrossover.setTargetValue (lowCrossover);
    smoothedHighCrossover.setTargetValue (
        juce::jmax (highCrossoverParameter->load(), lowCrossover * 1.5f));

    smoothedLowDrive.setTargetValue (
        juce::Decibels::decibelsToGain (lowDriveParameter->load()));
    smoothedMidDrive.setTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load()));
    smoothedHighDrive.setTargetValue (
        juce::Decibels::decibelsToGain (highDriveParameter->load()));

    int samplesUntilRetune = 0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (samplesUntilRetune <= 0)
        {
            updateFilterCoefficients();
            samplesUntilRetune = retuneInterval;
        }

        --samplesUntilRetune;

        const auto lowDriveGain  = smoothedLowDrive.getNextValue();
        const auto midDriveGain  = smoothedMidDrive.getNextValue();
        const auto highDriveGain = smoothedHighDrive.getNextValue();
        const auto wetMix        = smoothedWet.getNextValue();
        const auto outputGain    = smoothedOutputGain.getNextValue();
        const auto dryMix        = 1.0f - wetMix;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            // Splitting by subtraction makes the three bands sum back to the
            // dry signal exactly, so the crossover adds no phase or level
            // change of its own.
            const auto low  = lowCrossoverFilters.process (channel, dry);
            const auto rest = dry - low;
            const auto mid  = midCrossoverFilters.process (channel, rest);
            const auto high = rest - mid;

            const auto wet = saturate (low, lowDriveGain)
                             + saturate (mid, midDriveGain)
                             + saturate (high, highDriveGain);

            buffer.setSample (channel, sample, (wet * wetMix + dry * dryMix) * outputGain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandSaturatorAudioProcessor::createEditor()
{
    return new MyFirstMultibandSaturatorAudioProcessorEditor (*this);
}

bool MyFirstMultibandSaturatorAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstMultibandSaturatorAudioProcessor::getName() const
{
    return "MyFirstMultibandSaturator";
}

bool MyFirstMultibandSaturatorAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstMultibandSaturatorAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstMultibandSaturatorAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstMultibandSaturatorAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstMultibandSaturatorAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstMultibandSaturatorAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstMultibandSaturatorAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstMultibandSaturatorAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstMultibandSaturatorAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstMultibandSaturatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandSaturatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandSaturatorAudioProcessor();
}
