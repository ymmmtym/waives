#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 2) + " ms"; }

    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }
    float parseMilliseconds (const juce::String& text) { return text.trim().getFloatValue(); }

    // One beat is a quarter note, so a 1/N note lasts 4/N beats.
    constexpr std::array<double, 6> rateDenominators { 1.0, 2.0, 4.0, 8.0, 16.0, 32.0 };
    constexpr std::array<int, 3> patternLengths { 4, 8, 16 };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTranceGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        juce::StringArray { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32" }, 4));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::steps, versionHint }, "Steps",
        juce::StringArray { "4", "8", "16" }, 2));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    auto shapeRange = juce::NormalisableRange<float> { 0.5f, 50.0f, 0.01f };
    shapeRange.setSkewForCentre (5.0f);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shape, versionHint }, "Shape",
        shapeRange, 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    // Default pattern is a plain 1/8 pulse: every other sixteenth is open.
    for (int step = 1; step <= ParamIDs::maxSteps; ++step)
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::stepId (step), versionHint },
            "Step " + juce::String (step), (step % 2) == 1));

    return layout;
}

MyFirstTranceGateAudioProcessor::MyFirstTranceGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter   = apvts.getRawParameterValue (ParamIDs::rate);
    stepsParameter  = apvts.getRawParameterValue (ParamIDs::steps);
    depthParameter  = apvts.getRawParameterValue (ParamIDs::depth);
    shapeParameter  = apvts.getRawParameterValue (ParamIDs::shape);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);

    for (int step = 1; step <= ParamIDs::maxSteps; ++step)
        stepParameters[(size_t) (step - 1)] = apvts.getRawParameterValue (ParamIDs::stepId (step));
}

MyFirstTranceGateAudioProcessor::~MyFirstTranceGateAudioProcessor() = default;

//==============================================================================
void MyFirstTranceGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // A fresh instance starts with the gate open, which is what a pattern of
    // all-open steps produces.
    gateGain = 1.0f;
    stepIndex = 0;
    stepProgress = 0.0;
    lastBpm = 120.0;

    currentGain.store (1.0f, std::memory_order_relaxed);
    currentStep.store (0, std::memory_order_relaxed);
}

void MyFirstTranceGateAudioProcessor::releaseResources()
{
}

bool MyFirstTranceGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTranceGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTranceGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTranceGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto depth = juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f);

    const auto rateIndex = juce::jlimit (0, 5, (int) rateParameter->load());
    const auto lengthIndex = juce::jlimit (0, 2, (int) stepsParameter->load());

    const auto stepBeats = 4.0 / rateDenominators[(size_t) rateIndex];
    const auto patternLength = patternLengths[(size_t) lengthIndex];

    // Snapshot the pattern once per block; reading the atomics per sample would
    // be pointless traffic and the audio thread owns the timing anyway.
    std::array<bool, ParamIDs::maxSteps> stepOpen {};

    for (size_t index = 0; index < stepOpen.size(); ++index)
        stepOpen[index] = stepParameters[index]->load() > 0.5f;

    // One-pole coefficient for the requested glide time (63 % in `shape` ms).
    const auto shapeSeconds = juce::jmax (0.0002, (double) shapeParameter->load() * 0.001);
    const auto glideCoefficient = (float) (1.0 - std::exp (-1.0 / (shapeSeconds * sampleRate)));

    // Follow the host's timeline when it is running; otherwise free-run at the
    // last tempo we saw so the pattern still moves in a stopped transport.
    auto bpm = lastBpm;
    auto transportValid = false;
    auto ppq = 0.0;

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            if (const auto hostBpm = position->getBpm())
                bpm = juce::jlimit (20.0, 400.0, *hostBpm);

            if (const auto hostPpq = position->getPpqPosition())
            {
                ppq = *hostPpq;
                transportValid = position->getIsPlaying();
            }
        }
    }

    lastBpm = bpm;

    if (transportValid)
    {
        const auto globalStep = std::floor (ppq / stepBeats + 1.0e-9);
        stepIndex = ((int) globalStep % patternLength + patternLength) % patternLength;
        stepProgress = juce::jlimit (0.0, 0.999999, ppq / stepBeats - globalStep);
    }

    const auto beatsPerSample = bpm / (60.0 * sampleRate);
    const auto stepIncrement = beatsPerSample / stepBeats;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto target = stepOpen[(size_t) stepIndex] ? 1.0f : 1.0f - depth;

        gateGain += (target - gateGain) * glideCoefficient;

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto processed = input * gateGain;

            // Exact endpoints keep the 100 % / 0 % / unity paths bit-transparent.
            const auto output = wet >= 1.0f ? processed
                              : wet <= 0.0f ? input
                                            : input + wet * (processed - input);

            buffer.setSample (channel, sample, output);
        }

        currentGain.store (gateGain, std::memory_order_relaxed);
        currentStep.store (stepIndex, std::memory_order_relaxed);

        stepProgress += stepIncrement;

        if (stepProgress >= 1.0)
        {
            stepProgress -= std::floor (stepProgress);
            stepIndex = (stepIndex + 1) % patternLength;
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTranceGateAudioProcessor::createEditor()
{
    return new MyFirstTranceGateAudioProcessorEditor (*this);
}

bool MyFirstTranceGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTranceGateAudioProcessor::getName() const
{
    return "MyFirstTranceGate";
}

bool MyFirstTranceGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTranceGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstTranceGateAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTranceGateAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTranceGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTranceGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTranceGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTranceGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTranceGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTranceGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTranceGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTranceGateAudioProcessor();
}
