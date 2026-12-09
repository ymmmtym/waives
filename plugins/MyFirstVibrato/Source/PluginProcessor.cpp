#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <array>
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
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 2) + " Hz"; }
    juce::String formatMilliseconds (float milliseconds, int) { return juce::String (milliseconds, 2) + " ms"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDegrees (float degrees, int) { return juce::String (degrees, 0) + "\u00b0"; }

    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVibratoAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.05f, 12.0f, 5.0f), 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, MyFirstVibratoAudioProcessor::maxDepthMilliseconds, 0.01f },
        5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::stereo, versionHint }, "Stereo",
        juce::NormalisableRange<float> { 0.0f, 180.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDegrees)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstVibratoAudioProcessor::MyFirstVibratoAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter   = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter  = apvts.getRawParameterValue (ParamIDs::depth);
    stereoParameter = apvts.getRawParameterValue (ParamIDs::stereo);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstVibratoAudioProcessor::~MyFirstVibratoAudioProcessor() = default;

//==============================================================================
void MyFirstVibratoAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto sampleRateFloat = (float) sampleRate;
    const auto maxDepthSamples = maxDepthMilliseconds * 0.001f * sampleRateFloat;

    // +4: the read is clamped to [1, capacity - 2] and the deepest tap sits one
    // sample behind the write head.
    delayLine.prepare (2, (int) std::ceil (maxDepthSamples) + 4);

    constexpr double rampSeconds = 0.02;

    smoothedDepthSamples.reset (sampleRate, rampSeconds);
    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedPhaseOffset.reset (sampleRate, rampSeconds);

    smoothedDepthSamples.setCurrentAndTargetValue (depthParameter->load() * 0.001f * sampleRateFloat);
    smoothedPhaseOffset.setCurrentAndTargetValue (juce::degreesToRadians (stereoParameter->load()));

    // A session saved with bypass engaged starts silent, so the first block does
    // not ramp down from full wet.
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    lfoPhase = 0.0;
    currentDelayMilliseconds.store (0.0f, std::memory_order_relaxed);
}

void MyFirstVibratoAudioProcessor::releaseResources()
{
}

bool MyFirstVibratoAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstVibratoAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstVibratoAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstVibratoAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto rateHz = juce::jmax (0.01f, rateParameter->load());
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedDepthSamples.setTargetValue (depthParameter->load() * 0.001f * (float) sampleRate);
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedPhaseOffset.setTargetValue (juce::degreesToRadians (stereoParameter->load()));

    const auto phaseIncrement = (double) rateHz / sampleRate;
    const auto activeChannels = juce::jmin (numChannels, 2);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto depthSamples = smoothedDepthSamples.getNextValue();
        const auto mix = smoothedMix.getNextValue();
        const auto phaseOffset = smoothedPhaseOffset.getNextValue();

        std::array<float, 2> delayed {};

        for (int channel = 0; channel < activeChannels; ++channel)
        {
            const auto channelPhase = lfoPhase
                                      + (channel == 1 ? (double) phaseOffset
                                                            / juce::MathConstants<double>::twoPi
                                                      : 0.0);
            const auto wrapped = channelPhase - std::floor (channelPhase);

            // Unipolar cosine: 0 at the top of the cycle and 1 at the bottom, so
            // the tap never reads ahead of the write head. Depth 0 therefore
            // leaves the delay at exactly one sample, which is bit-transparent
            // apart from that single sample of shift.
            const auto modulation = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * wrapped);
            const auto delaySamples = 1.0f + depthSamples * (float) modulation;

            delayed[(size_t) channel] = delayLine.read (channel, delaySamples);
        }

        for (int channel = 0; channel < activeChannels; ++channel)
            delayLine.write (channel, buffer.getSample (channel, sample));

        delayLine.advance();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto wet = channel < activeChannels ? delayed[(size_t) channel] : input;

            // Exact endpoints keep the dry paths bit-transparent.
            const auto output = mix >= 1.0f ? wet
                              : mix <= 0.0f ? input
                                            : input + mix * (wet - input);

            buffer.setSample (channel, sample, output);
        }

        if (activeChannels > 0)
            currentDelayMilliseconds.store ((1.0f + depthSamples * 0.5f) * 1000.0f / (float) sampleRate,
                                            std::memory_order_relaxed);

        lfoPhase += phaseIncrement;

        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVibratoAudioProcessor::createEditor()
{
    return new MyFirstVibratoAudioProcessorEditor (*this);
}

bool MyFirstVibratoAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVibratoAudioProcessor::getName() const
{
    return "MyFirstVibrato";
}

bool MyFirstVibratoAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVibratoAudioProcessor::producesMidi() const { return false; }
bool MyFirstVibratoAudioProcessor::isMidiEffect() const { return false; }
double MyFirstVibratoAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstVibratoAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVibratoAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVibratoAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVibratoAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVibratoAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVibratoAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVibratoAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVibratoAudioProcessor();
}
