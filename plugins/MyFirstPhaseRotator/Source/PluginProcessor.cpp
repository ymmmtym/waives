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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // A gentle Q keeps the rotation broad, which is what aligning two mics
    // wants; a high Q would rotate only a narrow band.
    constexpr double rotationQ = 0.5;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPhaseRotatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 2000.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::blend, versionHint }, "Blend",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstPhaseRotatorAudioProcessor::MyFirstPhaseRotatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    blendParameter     = apvts.getRawParameterValue (ParamIDs::blend);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPhaseRotatorAudioProcessor::~MyFirstPhaseRotatorAudioProcessor() = default;

//==============================================================================
void MyFirstPhaseRotatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedBlend.reset (sampleRate, 0.02);
    smoothedBlend.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                                ? 0.0f
                                                : blendParameter->load() * 0.01f);

    currentFrequency = -1.0f;
    applyCoefficients ((double) frequencyParameter->load(), true);
}

void MyFirstPhaseRotatorAudioProcessor::releaseResources()
{
}

bool MyFirstPhaseRotatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstPhaseRotatorAudioProcessor::applyCoefficients (double frequencyHz,
                                                           bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    currentFrequency = (float) frequencyHz;

    const auto coefficients = waives::dsp::allPass (sampleRate, frequencyHz, rotationQ);

    for (auto& filter : filters)
    {
        filter.setCoefficients (coefficients);

        if (resetState)
            filter.reset();
    }
}

//==============================================================================
void MyFirstPhaseRotatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPhaseRotatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstPhaseRotatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto frequency = frequencyParameter->load();

    // The corner is not smoothed, so a change resets the filters: carrying the
    // old frequency's state into the new coefficients would ring.
    if (std::abs (frequency - currentFrequency) > 0.001f * juce::jmax (1.0f, currentFrequency))
        applyCoefficients ((double) frequency, true);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedBlend.setTargetValue (bypassed ? 0.0f : blendParameter->load() * 0.01f);

    const auto processedChannels = juce::jmin (numChannels, (int) filters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto blend = smoothedBlend.getNextValue();

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto rotated = filters[(size_t) channel].processSample (dry);

            buffer.setSample (channel, sample, dry + blend * (rotated - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPhaseRotatorAudioProcessor::createEditor()
{
    return new MyFirstPhaseRotatorAudioProcessorEditor (*this);
}

bool MyFirstPhaseRotatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPhaseRotatorAudioProcessor::getName() const
{
    return "MyFirstPhaseRotator";
}

bool MyFirstPhaseRotatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstPhaseRotatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstPhaseRotatorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstPhaseRotatorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstPhaseRotatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstPhaseRotatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstPhaseRotatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstPhaseRotatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstPhaseRotatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPhaseRotatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstPhaseRotatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPhaseRotatorAudioProcessor();
}
