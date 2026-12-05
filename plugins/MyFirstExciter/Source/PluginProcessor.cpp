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
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatHertz (float hertz, int)
    {
        const auto rounded = std::round (hertz);

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto numeric = text.trim().getFloatValue();
        return text.containsIgnoreCase ("kHz") ? numeric * 1000.0f : numeric;
    }

    // Fourth-order Linkwitz-Riley: two identical Q = 0.707 sections per band.
    // The two bands are in phase, so LP + HP is flat all the way through.
    constexpr std::array<double, 2> crossoverQs { 0.7071067811865476, 0.7071067811865476 };

}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstExciterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Split",
        makeLogRange (2000.0f, 12000.0f, 6000.0f), 5000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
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

MyFirstExciterAudioProcessor::MyFirstExciterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    driveParameter     = apvts.getRawParameterValue (ParamIDs::drive);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstExciterAudioProcessor::~MyFirstExciterAudioProcessor() = default;

//==============================================================================
void MyFirstExciterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from the processed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    for (auto& channelFilters : highPassFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    for (auto& channelFilters : lowPassFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    lastSplitFrequency = -1.0f;
    currentSplitSampleRate = 0.0;
}

void MyFirstExciterAudioProcessor::releaseResources()
{
}

bool MyFirstExciterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstExciterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstExciterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstExciterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto splitFrequency = frequencyParameter->load();
    const auto driveGain = juce::Decibels::decibelsToGain (driveParameter->load());

    // Rebuilding the coefficients per block keeps retuning off the sample loop;
    // the reset avoids stale state ringing through the new split.
    if (std::abs (splitFrequency - lastSplitFrequency) > 1.0e-6f
        || std::abs (sampleRate - currentSplitSampleRate) > 1.0e-9)
    {
        for (size_t section = 0; section < crossoverQs.size(); ++section)
        {
            const auto highCoefficients = waives::dsp::highPass (sampleRate, splitFrequency,
                                                                 crossoverQs[section]);
            const auto lowCoefficients = waives::dsp::lowPass (sampleRate, splitFrequency,
                                                               crossoverQs[section]);

            for (int channel = 0; channel < maxChannels; ++channel)
            {
                auto& high = highPassFilters[(size_t) channel][section];
                high.setCoefficients (highCoefficients);
                high.reset();

                auto& low = lowPassFilters[(size_t) channel][section];
                low.setCoefficients (lowCoefficients);
                low.reset();
            }
        }

        lastSplitFrequency = splitFrequency;
        currentSplitSampleRate = sampleRate;
    }

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& high = highPassFilters[(size_t) channel];
            auto& low = lowPassFilters[(size_t) channel];
            const auto input = buffer.getSample (channel, sample);

            const auto highBand = high[1].processSample (high[0].processSample (input));
            const auto lowBand = low[1].processSample (low[0].processSample (input));

            // tanh only ever sees the top band, so the bass stays clean.
            const auto excited = lowBand + std::tanh (highBand * driveGain);
            const auto blended = input + (excited - input) * wet;

            buffer.setSample (channel, sample, blended * outputGain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstExciterAudioProcessor::createEditor()
{
    return new MyFirstExciterAudioProcessorEditor (*this);
}

bool MyFirstExciterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstExciterAudioProcessor::getName() const
{
    return "MyFirstExciter";
}

bool MyFirstExciterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstExciterAudioProcessor::producesMidi() const { return false; }
bool MyFirstExciterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstExciterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstExciterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstExciterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstExciterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstExciterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstExciterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstExciterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstExciterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstExciterAudioProcessor();
}
