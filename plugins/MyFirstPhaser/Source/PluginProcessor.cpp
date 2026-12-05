#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, 2) + " Hz";
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // The sweep stays well inside the audio band, so the comb never folds back
    // at the top of the range.
    constexpr double minimumSweepHz = 200.0;
    constexpr double maximumSweepHz = 2000.0;

    // A first-order all-pass coefficient for the given corner frequency.
    float allPassCoefficient (double frequency, double sampleRate) noexcept
    {
        const auto tangent = std::tan (juce::MathConstants<double>::pi
                                       * juce::jlimit (20.0, sampleRate * 0.45, frequency)
                                       / sampleRate);

        return (float) ((tangent - 1.0) / (tangent + 1.0));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPhaserAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        juce::NormalisableRange<float> { 0.05f, 8.0f, 0.01f, 0.4f }, 0.5f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 95.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstPhaserAudioProcessor::MyFirstPhaserAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter     = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter    = apvts.getRawParameterValue (ParamIDs::depth);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPhaserAudioProcessor::~MyFirstPhaserAudioProcessor() = default;

//==============================================================================
void MyFirstPhaserAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWet.reset (sampleRate, 0.02);
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& channel : stageState)
        channel.fill (0.0f);

    feedbackState.fill (0.0f);
    lfoPhase = 0.0f;
}

void MyFirstPhaserAudioProcessor::releaseResources()
{
}

bool MyFirstPhaserAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstPhaserAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPhaserAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    // Zero latency, so a plain crossfade to the dry input is sample-aligned.
    processInternal (buffer, true);
}

void MyFirstPhaserAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto rateHz = juce::jlimit (0.01f, 20.0f, rateParameter->load());
    const auto depth  = juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f);
    const auto feedback = juce::jlimit (0.0f, 0.95f, feedbackParameter->load() * 0.01f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto phaseIncrement = (float) (rateHz / sampleRate);
    const auto sweepRatio = (float) (maximumSweepHz / minimumSweepHz);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        lfoPhase += phaseIncrement;

        if (lfoPhase >= 1.0f)
            lfoPhase -= 1.0f;

        // Unipolar sweep so DEPTH 0 parks the comb at its lowest corner.
        const auto lfo = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * lfoPhase);
        const auto corner = (float) minimumSweepHz * std::pow (sweepRatio, depth * lfo);
        const auto coefficient = allPassCoefficient (corner, sampleRate);

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            auto value = dry + feedback * feedbackState[(size_t) channel];

            for (int stage = 0; stage < numStages; ++stage)
            {
                auto& state = stageState[(size_t) channel][(size_t) stage];
                const auto output = -coefficient * value + state;
                state = value + coefficient * output;
                value = output;
            }

            feedbackState[(size_t) channel] = value;

            buffer.setSample (channel, sample, dry + wet * (value - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPhaserAudioProcessor::createEditor()
{
    return new MyFirstPhaserAudioProcessorEditor (*this);
}

bool MyFirstPhaserAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPhaserAudioProcessor::getName() const
{
    return "MyFirstPhaser";
}

bool MyFirstPhaserAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstPhaserAudioProcessor::producesMidi() const { return false; }
bool MyFirstPhaserAudioProcessor::isMidiEffect() const { return false; }
double MyFirstPhaserAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstPhaserAudioProcessor::getNumPrograms() { return 1; }
int MyFirstPhaserAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstPhaserAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstPhaserAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstPhaserAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPhaserAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstPhaserAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPhaserAudioProcessor();
}
