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

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }

    juce::String formatMilliseconds (float value, int)
    {
        return value < 10.0f ? juce::String (value, 1) + " ms"
                             : juce::String (value, 0) + " ms";
    }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowSplit, versionHint }, "Low split",
        makeLogRange (40.0f, 800.0f, 160.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highSplit, versionHint }, "High split",
        makeLogRange (400.0f, 16000.0f, 2000.0f), 2000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -80.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 80.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 5.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 2000.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::listen, versionHint }, "Listen",
        juce::StringArray { "Off", "Low", "Mid", "High" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandGateAudioProcessor::MyFirstMultibandGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowSplitParameter  = apvts.getRawParameterValue (ParamIDs::lowSplit);
    highSplitParameter = apvts.getRawParameterValue (ParamIDs::highSplit);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    rangeParameter     = apvts.getRawParameterValue (ParamIDs::range);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    listenParameter    = apvts.getRawParameterValue (ParamIDs::listen);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandGateAudioProcessor::~MyFirstMultibandGateAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWet.reset (sampleRate, smoothingSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    crossover.prepare (sampleRate);

    for (auto& gate : gates)
    {
        gate.prepare (sampleRate);
        gate.setTimes ((double) attackParameter->load(), (double) releaseParameter->load());
    }

    gainReductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstMultibandGateAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto rangeDb = juce::jlimit (0.0f, 80.0f, rangeParameter->load());
    const auto lowSplitHz = lowSplitParameter->load();
    // The two corners must not cross: a narrower mid band is worse than a
    // clamped one, and the split would lose its ordering.
    const auto highSplitHz = std::max (highSplitParameter->load(), lowSplitHz * 1.5f);
    const auto soloBand = juce::jlimit (-1, 2, (int) std::lround (listenParameter->load()) - 1);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // A range of 0 dB is the "off" position: the split would still colour the
    // signal, so the whole gate is skipped and the audio passes through.
    const auto gateActive = rangeDb > 0.0f;

    if (! gateActive)
        for (auto& gate : gates)
            gate.reset();

    for (auto& gate : gates)
        gate.setTimes ((double) attackParameter->load(), (double) releaseParameter->load());

    const auto channels = juce::jmin (waives::mbgate::Split::maxChannels, numChannels);
    auto lastReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (! gateActive && soloBand < 0)
            continue;

        if (sample % retuneInterval == 0)
            crossover.setSplits ((double) lowSplitHz, (double) highSplitHz);

        const auto wet = smoothedWet.getNextValue();

        std::array<std::array<float, waives::mbgate::numBands>, waives::mbgate::Split::maxChannels>
            bands {};

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);

            crossover.processSample (channel, input,
                                     bands[(size_t) channel][waives::mbgate::lowBand],
                                     bands[(size_t) channel][waives::mbgate::midBand],
                                     bands[(size_t) channel][waives::mbgate::highBand]);
        }

        std::array<float, waives::mbgate::numBands> gain { 1.0f, 1.0f, 1.0f };

        if (gateActive)
        {
            for (int band = 0; band < waives::mbgate::numBands; ++band)
            {
                // One detector for both channels keeps the image still when
                // only one side is above the threshold.
                auto detector = 0.0f;

                for (int channel = 0; channel < channels; ++channel)
                    detector = std::max (detector,
                                         std::abs (bands[(size_t) channel][(size_t) band]));

                gain[(size_t) band] = gates[(size_t) band].processSample (detector,
                                                                          thresholdDb, rangeDb);

                lastReductionDb = std::max (lastReductionDb,
                                            -20.0f * std::log10 (std::max (1.0e-6f, gain[(size_t) band])));
            }
        }

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto& band = bands[(size_t) channel];

            const auto processed = soloBand >= 0
                                       ? band[(size_t) soloBand]
                                       : band[0] * gain[0] + band[1] * gain[1] + band[2] * gain[2];

            const auto dry = buffer.getSample (channel, sample);
            buffer.setSample (channel, sample, wet * processed + (1.0f - wet) * dry);
        }
    }

    gainReductionDb.store (juce::jlimit (0.0f, 80.0f, lastReductionDb),
                           std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandGateAudioProcessor::createEditor()
{
    return new MyFirstMultibandGateAudioProcessorEditor (*this);
}

bool MyFirstMultibandGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandGateAudioProcessor::getName() const
{
    return "MyFirstMultibandGate";
}

bool MyFirstMultibandGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandGateAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMultibandGateAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMultibandGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandGateAudioProcessor();
}
