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

    // 0 dB means "no ceiling", so the band is skipped rather than clipped at
    // full scale; that keeps the default state a true bypass of the clipper.
    juce::String formatCeiling (float db, int)
    {
        if (db > -0.05f)
            return "Off";

        return juce::String (db, 1) + " dB";
    }

    float parseCeiling (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.startsWithIgnoreCase ("off"))
            return 0.0f;

        return trimmed.getFloatValue();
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

    // Ceilings at this gain or above are treated as "off"; 0 dB maps to exactly
    // 1.0, and smoothing approaches it from below.
    constexpr float ceilingOffGain = 0.99999f;

    juce::NormalisableRange<float> makeFrequencyRange (float minimum, float centre, float maximum)
    {
        juce::NormalisableRange<float> range (minimum, maximum, 1.0f);
        range.setSkewForCentre (centre);
        return range;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandClipperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto ceilingAttributes = []
    {
        return juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatCeiling)
            .withValueFromStringFunction (parseCeiling);
    };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCeiling, versionHint }, "Low Ceiling",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -3.0f,
        ceilingAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midCeiling, versionHint }, "Mid Ceiling",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, 0.0f,
        ceilingAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCeiling, versionHint }, "High Ceiling",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, 0.0f,
        ceilingAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, 6.0f,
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

MyFirstMultibandClipperAudioProcessor::MyFirstMultibandClipperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowCeilingParameter    = apvts.getRawParameterValue (ParamIDs::lowCeiling);
    midCeilingParameter    = apvts.getRawParameterValue (ParamIDs::midCeiling);
    highCeilingParameter   = apvts.getRawParameterValue (ParamIDs::highCeiling);
    kneeParameter          = apvts.getRawParameterValue (ParamIDs::knee);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandClipperAudioProcessor::~MyFirstMultibandClipperAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto* smoother : { &smoothedLowCeiling, &smoothedMidCeiling, &smoothedHighCeiling,
                            &smoothedKnee, &smoothedLowCrossover, &smoothedHighCrossover,
                            &smoothedOutputGain, &smoothedWet })
        smoother->reset (sampleRate, rampSeconds);

    // Starting at the stored values means a restored session plays at its own
    // settings from the first block instead of ramping in from a default.
    const auto bypassed = bypassParameter->load() > 0.5f;

    smoothedLowCeiling.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (lowCeilingParameter->load()));
    smoothedMidCeiling.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (midCeilingParameter->load()));
    smoothedHighCeiling.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (highCeilingParameter->load()));
    smoothedKnee.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (-kneeParameter->load()));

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

void MyFirstMultibandClipperAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandClipperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::updateFilterCoefficients() noexcept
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
void MyFirstMultibandClipperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandClipperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandClipperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    smoothedLowCeiling.setTargetValue (
        juce::Decibels::decibelsToGain (lowCeilingParameter->load()));
    smoothedMidCeiling.setTargetValue (
        juce::Decibels::decibelsToGain (midCeilingParameter->load()));
    smoothedHighCeiling.setTargetValue (
        juce::Decibels::decibelsToGain (highCeilingParameter->load()));
    smoothedKnee.setTargetValue (juce::Decibels::decibelsToGain (-kneeParameter->load()));

    int samplesUntilRetune = 0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (samplesUntilRetune <= 0)
        {
            updateFilterCoefficients();
            samplesUntilRetune = retuneInterval;
        }

        --samplesUntilRetune;

        const auto lowCeiling  = smoothedLowCeiling.getNextValue();
        const auto midCeiling  = smoothedMidCeiling.getNextValue();
        const auto highCeiling = smoothedHighCeiling.getNextValue();
        const auto kneeRatio   = smoothedKnee.getNextValue();
        const auto wetMix      = smoothedWet.getNextValue();
        const auto outputGain  = smoothedOutputGain.getNextValue();
        const auto dryMix      = 1.0f - wetMix;

        const auto lowOff  = lowCeiling  >= ceilingOffGain;
        const auto midOff  = midCeiling  >= ceilingOffGain;
        const auto highOff = highCeiling >= ceilingOffGain;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            // Splitting by subtraction makes the three bands sum back to the
            // dry signal exactly, so with every ceiling off the clipper is
            // transparent even though the crossovers still run.
            const auto low  = lowCrossoverFilters.process (channel, dry);
            const auto rest = dry - low;
            const auto mid  = midCrossoverFilters.process (channel, rest);
            const auto high = rest - mid;

            const auto wet = (lowOff  ? low
                                     : waives::dsp::softClip (low, lowCeiling, lowCeiling * kneeRatio))
                             + (midOff  ? mid
                                        : waives::dsp::softClip (mid, midCeiling, midCeiling * kneeRatio))
                             + (highOff ? high
                                        : waives::dsp::softClip (high, highCeiling, highCeiling * kneeRatio));

            buffer.setSample (channel, sample, (wet * wetMix + dry * dryMix) * outputGain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandClipperAudioProcessor::createEditor()
{
    return new MyFirstMultibandClipperAudioProcessorEditor (*this);
}

bool MyFirstMultibandClipperAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstMultibandClipperAudioProcessor::getName() const
{
    return "MyFirstMultibandClipper";
}

bool MyFirstMultibandClipperAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstMultibandClipperAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstMultibandClipperAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstMultibandClipperAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstMultibandClipperAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstMultibandClipperAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstMultibandClipperAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstMultibandClipperAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstMultibandClipperAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandClipperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandClipperAudioProcessor();
}
