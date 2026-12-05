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
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 2) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDegrees (float degrees, int) { return juce::String (degrees, 0) + "\u00b0"; }

    float parseHertz (const juce::String& text) { return text.trim().getFloatValue(); }
    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }
    float parseDegrees (const juce::String& text) { return text.trim().getFloatValue(); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTremoloAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.1f, 20.0f, 4.0f), 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::stereo, versionHint }, "Stereo",
        juce::NormalisableRange<float> { 0.0f, 180.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDegrees)
            .withValueFromStringFunction (parseDegrees)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTremoloAudioProcessor::MyFirstTremoloAudioProcessor()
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

MyFirstTremoloAudioProcessor::~MyFirstTremoloAudioProcessor() = default;

//==============================================================================
void MyFirstTremoloAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedPhaseOffset.reset (sampleRate, rampSeconds);

    smoothedDepth.setCurrentAndTargetValue (depthParameter->load() * 0.01f);
    smoothedPhaseOffset.setCurrentAndTargetValue (
        juce::degreesToRadians (stereoParameter->load()));

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // Starting at the top of the cycle means a fresh instance begins at unity
    // gain, which is what a depth of 0 % produces.
    lfoPhase = 0.0;
    currentGain.store (1.0f, std::memory_order_relaxed);
}

void MyFirstTremoloAudioProcessor::releaseResources()
{
}

bool MyFirstTremoloAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTremoloAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTremoloAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTremoloAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    smoothedDepth.setTargetValue (depthParameter->load() * 0.01f);
    smoothedPhaseOffset.setTargetValue (juce::degreesToRadians (stereoParameter->load()));
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto phaseIncrement = (double) rateHz / sampleRate;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto depth = smoothedDepth.getNextValue();
        const auto phaseOffset = smoothedPhaseOffset.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // One gain per channel: at 0 % the gain is exactly 1, which keeps the
        // plug-in bit-transparent.
        std::array<float, 2> gains {};

        for (int channel = 0; channel < juce::jmin (numChannels, 2); ++channel)
        {
            const auto phase = lfoPhase + (channel == 1 ? phaseOffset / juce::MathConstants<double>::twoPi
                                                        : 0.0);
            const auto wrapped = phase - std::floor (phase);

            // Unipolar sine: 1 at the top of the cycle, 0 at the bottom.
            const auto lfo = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * wrapped);
            gains[(size_t) channel] = 1.0f - depth * (float) lfo;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto processed = input * gains[(size_t) juce::jmin (channel, 1)];

            // Exact endpoints keep the 0 % / 100 % / unity paths bit-transparent.
            const auto output = wet >= 1.0f ? processed
                              : wet <= 0.0f ? input
                                            : input + wet * (processed - input);

            buffer.setSample (channel, sample, output);
        }

        currentGain.store (gains[0], std::memory_order_relaxed);

        lfoPhase += phaseIncrement;

        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTremoloAudioProcessor::createEditor()
{
    return new MyFirstTremoloAudioProcessorEditor (*this);
}

bool MyFirstTremoloAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTremoloAudioProcessor::getName() const
{
    return "MyFirstTremolo";
}

bool MyFirstTremoloAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTremoloAudioProcessor::producesMidi() const { return false; }
bool MyFirstTremoloAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTremoloAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTremoloAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTremoloAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTremoloAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTremoloAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTremoloAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTremoloAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTremoloAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTremoloAudioProcessor();
}
