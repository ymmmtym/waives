#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int versionHint = 1;
    constexpr double smoothingSeconds = 0.02;

    // Eight biquads per channel: retuning every 32 samples keeps the trig cost
    // far below a percent of the audio thread.
    constexpr int retuneInterval = 32;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatHertz (float hertz, int)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (hertz, 0) + " Hz";
    }

    // "kHz" has to be tested before the plain number is read, or 1.00 kHz
    // comes back as 1 Hz.
    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto value   = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("kHz") ? value * 1000.0f : value;
    }

    juce::String formatDecibels (float decibels, int)
    {
        return (decibels > 0.0f ? "+" : "") + juce::String (decibels, 1) + " dB";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCrossoverAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowMid, versionHint }, "Low / Mid",
        makeLogRange (40.0f, 1000.0f, 200.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midHigh, versionHint }, "Mid / High",
        makeLogRange (800.0f, 16000.0f, 3000.0f), 3000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    const auto gainRange = juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowGain, versionHint }, "Low Gain",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midGain, versionHint }, "Mid Gain",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highGain, versionHint }, "High Gain",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::solo, versionHint }, "Solo",
        juce::StringArray { "Off", "Low", "Mid", "High" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstCrossoverAudioProcessor::MyFirstCrossoverAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowMidParameter   = apvts.getRawParameterValue (ParamIDs::lowMid);
    midHighParameter  = apvts.getRawParameterValue (ParamIDs::midHigh);
    lowGainParameter  = apvts.getRawParameterValue (ParamIDs::lowGain);
    midGainParameter  = apvts.getRawParameterValue (ParamIDs::midGain);
    highGainParameter = apvts.getRawParameterValue (ParamIDs::highGain);
    soloParameter     = apvts.getRawParameterValue (ParamIDs::solo);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCrossoverAudioProcessor::~MyFirstCrossoverAudioProcessor() = default;

//==============================================================================
void MyFirstCrossoverAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLowMid.reset (sampleRate, smoothingSeconds);
    smoothedMidHigh.reset (sampleRate, smoothingSeconds);

    for (auto& gain : smoothedGains)
        gain.reset (sampleRate, smoothingSeconds);

    for (auto& mask : smoothedMasks)
        mask.reset (sampleRate, smoothingSeconds);

    smoothedWet.reset (sampleRate, smoothingSeconds);

    const auto lowMid  = lowMidParameter->load();
    const auto midHigh = midHighParameter->load();

    smoothedLowMid.setCurrentAndTargetValue (lowMid);
    smoothedMidHigh.setCurrentAndTargetValue (midHigh);

    smoothedGains[0].setCurrentAndTargetValue (juce::Decibels::decibelsToGain (lowGainParameter->load()));
    smoothedGains[1].setCurrentAndTargetValue (juce::Decibels::decibelsToGain (midGainParameter->load()));
    smoothedGains[2].setCurrentAndTargetValue (juce::Decibels::decibelsToGain (highGainParameter->load()));

    const auto solo = (int) soloParameter->load();

    for (size_t band = 0; band < smoothedMasks.size(); ++band)
        smoothedMasks[band].setCurrentAndTargetValue (solo == 0 || solo == (int) band + 1 ? 1.0f : 0.0f);

    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    splitter.prepare (juce::jmax (1, getTotalNumOutputChannels()));
    splitter.setCrossover (sampleRate, (double) lowMid, (double) midHigh);
    splitter.reset();
}

void MyFirstCrossoverAudioProcessor::releaseResources()
{
}

bool MyFirstCrossoverAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCrossoverAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCrossoverAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCrossoverAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto solo = (int) soloParameter->load();

    smoothedLowMid.setTargetValue (lowMidParameter->load());
    smoothedMidHigh.setTargetValue (midHighParameter->load());

    smoothedGains[0].setTargetValue (juce::Decibels::decibelsToGain (lowGainParameter->load()));
    smoothedGains[1].setTargetValue (juce::Decibels::decibelsToGain (midGainParameter->load()));
    smoothedGains[2].setTargetValue (juce::Decibels::decibelsToGain (highGainParameter->load()));

    for (size_t band = 0; band < smoothedMasks.size(); ++band)
        smoothedMasks[band].setTargetValue (solo == 0 || solo == (int) band + 1 ? 1.0f : 0.0f);

    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto lowMid  = smoothedLowMid.getNextValue();
        const auto midHigh = smoothedMidHigh.getNextValue();

        if (sample % retuneInterval == 0)
            splitter.setCrossover (sampleRate, (double) lowMid, (double) midHigh);

        const auto lowGain  = smoothedGains[0].getNextValue() * smoothedMasks[0].getNextValue();
        const auto midGain  = smoothedGains[1].getNextValue() * smoothedMasks[1].getNextValue();
        const auto highGain = smoothedGains[2].getNextValue() * smoothedMasks[2].getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            float low = 0.0f, mid = 0.0f, high = 0.0f;
            splitter.processSample (channel, dry, low, mid, high);

            const auto effected = low * lowGain + mid * midGain + high * highGain;
            buffer.setSample (channel, sample, wet * effected + (1.0f - wet) * dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCrossoverAudioProcessor::createEditor()
{
    return new MyFirstCrossoverAudioProcessorEditor (*this);
}

bool MyFirstCrossoverAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCrossoverAudioProcessor::getName() const
{
    return "MyFirstCrossover";
}

bool MyFirstCrossoverAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCrossoverAudioProcessor::producesMidi() const { return false; }
bool MyFirstCrossoverAudioProcessor::isMidiEffect() const { return false; }
double MyFirstCrossoverAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCrossoverAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCrossoverAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCrossoverAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCrossoverAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCrossoverAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCrossoverAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCrossoverAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCrossoverAudioProcessor();
}
