#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int versionHint = 1;
    constexpr double smoothingSeconds = 0.02;

    // Retuning costs a handful of trig calls, so it runs every 32 samples
    // instead of every sample; at 48 kHz that is under a millisecond.
    constexpr int retuneInterval = 32;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLowCutAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 500.0f, 100.0f), 80.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::slope, versionHint }, "Slope",
        juce::StringArray { "12 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 50.0f, 150.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::monitor, versionHint }, "Monitor",
        juce::StringArray { "Full", "Removed band" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstLowCutAudioProcessor::MyFirstLowCutAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    slopeParameter     = apvts.getRawParameterValue (ParamIDs::slope);
    resonanceParameter = apvts.getRawParameterValue (ParamIDs::resonance);
    monitorParameter   = apvts.getRawParameterValue (ParamIDs::monitor);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLowCutAudioProcessor::~MyFirstLowCutAudioProcessor() = default;

//==============================================================================
void MyFirstLowCutAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedFrequency.reset (sampleRate, smoothingSeconds);
    smoothedResonance.reset (sampleRate, smoothingSeconds);
    smoothedMonitor.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    smoothedResonance.setCurrentAndTargetValue (resonanceParameter->load() * 0.01f);
    smoothedMonitor.setCurrentAndTargetValue (monitorParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    engine.prepare (2);
    engine.setParameters (sampleRate,
                          (double) frequencyParameter->load(),
                          (double) resonanceParameter->load() * 0.01,
                          (int) slopeParameter->load() + 1);
}

void MyFirstLowCutAudioProcessor::releaseResources()
{
}

bool MyFirstLowCutAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLowCutAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLowCutAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLowCutAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    const auto numStages = (int) slopeParameter->load() + 1;

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedResonance.setTargetValue (juce::jlimit (0.5f, 1.5f,
                                                    resonanceParameter->load() * 0.01f));
    smoothedMonitor.setTargetValue (monitorParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto frequency = smoothedFrequency.getNextValue();
        const auto resonance = smoothedResonance.getNextValue();
        const auto monitor = smoothedMonitor.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        if (sample % retuneInterval == 0)
            engine.setParameters (sampleRate, (double) frequency, (double) resonance, numStages);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = engine.processChannel (channel, dry);

            // The monitor blends in the low-pass twin of the high-pass, so
            // "Removed band" is what the filter takes away.
            const auto removed = engine.processRemoved (channel, dry);
            const auto effected = filtered + monitor * (removed - filtered);
            buffer.setSample (channel, sample, wet * effected + (1.0f - wet) * dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLowCutAudioProcessor::createEditor()
{
    return new MyFirstLowCutAudioProcessorEditor (*this);
}

bool MyFirstLowCutAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLowCutAudioProcessor::getName() const
{
    return "MyFirstLowCut";
}

bool MyFirstLowCutAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLowCutAudioProcessor::producesMidi() const { return false; }
bool MyFirstLowCutAudioProcessor::isMidiEffect() const { return false; }
double MyFirstLowCutAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstLowCutAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLowCutAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLowCutAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLowCutAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLowCutAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLowCutAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLowCutAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLowCutAudioProcessor();
}
