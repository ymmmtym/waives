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
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding, not before: 999.96 ms would print
        // as "1000.0 ms", which parses back as 1000 ms and prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    constexpr double wetRampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoGainAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::target, versionHint }, "Target",
        juce::NormalisableRange<float> { -40.0f, 0.0f, 0.1f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::maxGain, versionHint }, "Max Gain",
        juce::NormalisableRange<float> { 0.0f, 30.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::gate, versionHint }, "Gate",
        juce::NormalisableRange<float> { -90.0f, -40.0f, 0.1f }, -70.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 200.0f, 20.0f), 20.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 2000.0f, 400.0f), 400.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAutoGainAudioProcessor::MyFirstAutoGainAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    targetParameter  = apvts.getRawParameterValue (ParamIDs::target);
    maxGainParameter = apvts.getRawParameterValue (ParamIDs::maxGain);
    gateParameter    = apvts.getRawParameterValue (ParamIDs::gate);
    attackParameter  = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoGainAudioProcessor::~MyFirstAutoGainAudioProcessor() = default;

//==============================================================================
void MyFirstAutoGainAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    autoGain.prepare (sampleRate);
    autoGain.setSettings ({ targetParameter->load(),
                            maxGainParameter->load(),
                            gateParameter->load(),
                            attackParameter->load(),
                            releaseParameter->load() });

    smoothedWet.reset (sampleRate, wetRampSeconds);
    // A session saved with the bypass engaged starts silent instead of ramping
    // down from the wet gain on the first block.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    currentGainDb.store (0.0f, std::memory_order_relaxed);
    inputLevelDb.store (-120.0f, std::memory_order_relaxed);
}

void MyFirstAutoGainAudioProcessor::releaseResources()
{
}

bool MyFirstAutoGainAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAutoGainAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoGainAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAutoGainAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    autoGain.setSettings ({ targetParameter->load(),
                            maxGainParameter->load(),
                            gateParameter->load(),
                            attackParameter->load(),
                            releaseParameter->load() });

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Linked detector: the loudest channel drives the gain, so a transient
        // on one side does not move the stereo image.
        float peak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, sample)));

        const auto gain = autoGain.processDetector (peak);
        const auto wet = smoothedWet.getNextValue();
        const auto applied = gain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * applied);
    }

    currentGainDb.store (autoGain.getGainDb(), std::memory_order_relaxed);
    inputLevelDb.store (autoGain.getLevelDb(), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoGainAudioProcessor::createEditor()
{
    return new MyFirstAutoGainAudioProcessorEditor (*this);
}

bool MyFirstAutoGainAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAutoGainAudioProcessor::getName() const
{
    return "MyFirstAutoGain";
}

bool MyFirstAutoGainAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAutoGainAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoGainAudioProcessor::isMidiEffect() const { return false; }
double MyFirstAutoGainAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAutoGainAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoGainAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoGainAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoGainAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAutoGainAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoGainAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAutoGainAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoGainAudioProcessor();
}
