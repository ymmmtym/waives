#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // A range whose 0..1 midpoint lands on `centre`, i.e. a log-style control.
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        return std::round (hertz) >= 1000.0f
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (hertz, 0) + " Hz";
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

    juce::String formatPan (float value, int)
    {
        if (std::abs (value) < 0.005f)
            return "C";

        const auto percent = (int) std::round (std::abs (value) * 100.0f);
        return juce::String (percent) + (value < 0.0f ? " L" : " R");
    }

    // The CLAP validator round-trips every parameter through its text, so the
    // pan label has to parse back to the value it was made from.
    float parsePan (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.startsWithIgnoreCase ("C"))
            return 0.0f;

        const auto percent = trimmed.retainCharacters ("0123456789.").getFloatValue();

        return (trimmed.endsWithIgnoreCase ("L") ? -percent : percent) * 0.01f;
    }

    // A balance law that is exactly unity at centre: moving a band only ever
    // attenuates the opposite side, so a centred band is a true pass-through.
    float balanceGainLeft (float pan) noexcept  { return pan > 0.0f ? 1.0f - pan : 1.0f; }
    float balanceGainRight (float pan) noexcept { return pan < 0.0f ? 1.0f + pan : 1.0f; }

    // Butterworth Q; two cascaded sections make the Linkwitz-Riley 4th order.
    constexpr double crossoverQ = 0.70710678118654752;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralPanAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        makeLogRange (60.0f, 800.0f, 250.0f), 250.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        makeLogRange (1000.0f, 12000.0f, 3000.0f), 3000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowPan, versionHint }, "Low Pan",
        juce::NormalisableRange<float> { -1.0f, 1.0f, 0.001f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPan)
            .withValueFromStringFunction (parsePan)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midPan, versionHint }, "Mid Pan",
        juce::NormalisableRange<float> { -1.0f, 1.0f, 0.001f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPan)
            .withValueFromStringFunction (parsePan)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highPan, versionHint }, "High Pan",
        juce::NormalisableRange<float> { -1.0f, 1.0f, 0.001f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPan)
            .withValueFromStringFunction (parsePan)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralPanAudioProcessor::MyFirstSpectralPanAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    lowPanParameter        = apvts.getRawParameterValue (ParamIDs::lowPan);
    midPanParameter        = apvts.getRawParameterValue (ParamIDs::midPan);
    highPanParameter       = apvts.getRawParameterValue (ParamIDs::highPan);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralPanAudioProcessor::~MyFirstSpectralPanAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralPanAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLowPan.reset (sampleRate, 0.02);
    smoothedLowPan.setCurrentAndTargetValue (lowPanParameter->load());

    smoothedMidPan.reset (sampleRate, 0.02);
    smoothedMidPan.setCurrentAndTargetValue (midPanParameter->load());

    smoothedHighPan.reset (sampleRate, 0.02);
    smoothedHighPan.setCurrentAndTargetValue (highPanParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    lowCrossoverHz = -1.0;
    highCrossoverHz = -1.0;
    applyCrossovers ((double) lowCrossoverParameter->load(),
                     (double) highCrossoverParameter->load(), true);
}

void MyFirstSpectralPanAudioProcessor::releaseResources()
{
}

bool MyFirstSpectralPanAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstSpectralPanAudioProcessor::applyCrossovers (double lowHz, double highHz,
                                                        bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    lowCrossoverHz  = lowHz;
    highCrossoverHz = highHz;

    const auto lowPass   = waives::dsp::lowPass (sampleRate, lowHz, crossoverQ);
    const auto lowHigh   = waives::dsp::highPass (sampleRate, lowHz, crossoverQ);
    const auto midLow    = waives::dsp::lowPass (sampleRate, highHz, crossoverQ);
    const auto highHigh  = waives::dsp::highPass (sampleRate, highHz, crossoverQ);

    for (auto& split : splits)
    {
        split.lowA.setCoefficients (lowPass);
        split.lowB.setCoefficients (lowPass);
        split.midHighA.setCoefficients (lowHigh);
        split.midHighB.setCoefficients (lowHigh);
        split.midLowA.setCoefficients (midLow);
        split.midLowB.setCoefficients (midLow);
        split.highA.setCoefficients (highHigh);
        split.highB.setCoefficients (highHigh);

        if (resetState)
        {
            split.lowA.reset();
            split.lowB.reset();
            split.midHighA.reset();
            split.midHighB.reset();
            split.midLowA.reset();
            split.midLowB.reset();
            split.highA.reset();
            split.highB.reset();
        }
    }
}

//==============================================================================
void MyFirstSpectralPanAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralPanAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralPanAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto lowX  = (double) lowCrossoverParameter->load();
    const auto highX = (double) highCrossoverParameter->load();

    // Crossovers are not smoothed: a change resets the sections so the old
    // band state cannot ring at the new corner frequency.
    if (std::abs (lowX - lowCrossoverHz) > 0.01 * juce::jmax (1.0, lowCrossoverHz)
        || std::abs (highX - highCrossoverHz) > 0.01 * juce::jmax (1.0, highCrossoverHz))
        applyCrossovers (lowX, highX, true);

    smoothedLowPan.setTargetValue (lowPanParameter->load());
    smoothedMidPan.setTargetValue (midPanParameter->load());
    smoothedHighPan.setTargetValue (highPanParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, (int) splits.size());
    const auto stereo = filteredChannels >= 2;

    std::array<float, 2> lowBand { 0.0f, 0.0f };
    std::array<float, 2> midBand { 0.0f, 0.0f };
    std::array<float, 2> highBand { 0.0f, 0.0f };

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto lowPan  = smoothedLowPan.getNextValue();
        const auto midPan  = smoothedMidPan.getNextValue();
        const auto highPan = smoothedHighPan.getNextValue();

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            auto& split = splits[(size_t) channel];
            const auto dry = buffer.getSample (channel, sample);

            const auto low = split.lowB.processSample (split.lowA.processSample (dry));

            const auto highSide = split.midHighB.processSample (
                split.midHighA.processSample (dry));
            const auto mid = split.midLowB.processSample (split.midLowA.processSample (highSide));
            const auto high = split.highB.processSample (split.highA.processSample (highSide));

            lowBand[(size_t) channel]  = low;
            midBand[(size_t) channel]  = mid;
            highBand[(size_t) channel] = high;
        }

        if (stereo)
        {
            const auto left = lowBand[0] * balanceGainLeft (lowPan)
                              + midBand[0] * balanceGainLeft (midPan)
                              + highBand[0] * balanceGainLeft (highPan);
            const auto right = lowBand[1] * balanceGainRight (lowPan)
                               + midBand[1] * balanceGainRight (midPan)
                               + highBand[1] * balanceGainRight (highPan);

            const auto dryLeft  = buffer.getSample (0, sample);
            const auto dryRight = buffer.getSample (1, sample);

            buffer.setSample (0, sample,
                              dryLeft + wet * (left * outputGain - dryLeft));
            buffer.setSample (1, sample,
                              dryRight + wet * (right * outputGain - dryRight));
        }
        else
        {
            // A mono bus has nowhere to pan to, so the bands are only summed.
            const auto dry = buffer.getSample (0, sample);
            const auto mono = lowBand[0] + midBand[0] + highBand[0];

            buffer.setSample (0, sample, dry + wet * (mono * outputGain - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralPanAudioProcessor::createEditor()
{
    return new MyFirstSpectralPanAudioProcessorEditor (*this);
}

bool MyFirstSpectralPanAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralPanAudioProcessor::getName() const
{
    return "MyFirstSpectralPan";
}

bool MyFirstSpectralPanAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralPanAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralPanAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralPanAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectralPanAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralPanAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralPanAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralPanAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralPanAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralPanAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralPanAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralPanAudioProcessor();
}
