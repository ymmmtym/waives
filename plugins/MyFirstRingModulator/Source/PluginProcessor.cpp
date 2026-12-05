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
    juce::String formatHertz (float hertz, int)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (hertz, 1) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    juce::String formatDegrees (float degrees, int) { return juce::String (degrees, 0) + " deg"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr double twoPi = 6.283185307179586476925286766559;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstRingModulatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 5000.0f, 440.0f), 440.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 180.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("deg")
            .withStringFromValueFunction (formatDegrees)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstRingModulatorAudioProcessor::MyFirstRingModulatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    spreadParameter    = apvts.getRawParameterValue (ParamIDs::spread);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstRingModulatorAudioProcessor::~MyFirstRingModulatorAudioProcessor() = default;

//==============================================================================
void MyFirstRingModulatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full modulation.
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    carrierPhase = 0.0;
}

void MyFirstRingModulatorAudioProcessor::releaseResources()
{
}

bool MyFirstRingModulatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstRingModulatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstRingModulatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstRingModulatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedMix.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto increment = (double) frequencyParameter->load() / sampleRate;
    const auto spreadCycles = (double) spreadParameter->load() / 360.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto dry = 1.0f - mix;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto phase = carrierPhase + spreadCycles * (double) channel;
            const auto carrier = (float) std::sin (twoPi * phase);
            const auto input = buffer.getSample (channel, sample);

            // At mix == 0 this is an exact copy: dry * 1 + wet * 0.
            buffer.setSample (channel, sample,
                              input * dry + input * carrier * mix * outputGain);
        }

        carrierPhase += increment;

        if (carrierPhase >= 1.0)
            carrierPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstRingModulatorAudioProcessor::createEditor()
{
    return new MyFirstRingModulatorAudioProcessorEditor (*this);
}

bool MyFirstRingModulatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstRingModulatorAudioProcessor::getName() const
{
    return "MyFirstRingModulator";
}

bool MyFirstRingModulatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstRingModulatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstRingModulatorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstRingModulatorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstRingModulatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstRingModulatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstRingModulatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstRingModulatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstRingModulatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstRingModulatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstRingModulatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstRingModulatorAudioProcessor();
}
