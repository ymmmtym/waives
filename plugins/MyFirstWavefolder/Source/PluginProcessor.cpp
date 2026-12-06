#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    float parseDecibels (const juce::String& text) { return text.trim().getFloatValue(); }
    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }
}

//==============================================================================
float MyFirstWavefolderAudioProcessor::foldShape (float x) noexcept
{
    // Period 4 triangle: 0 -> 1 -> 0 -> -1 -> 0. The 0.25 offset puts the
    // unity-slope segment around zero, so small signals pass through unfolded.
    auto phase = x * 0.25f + 0.25f;
    phase -= std::floor (phase);

    return 1.0f - 4.0f * std::abs (phase - 0.5f);
}

float MyFirstWavefolderAudioProcessor::foldAntiderivative (float x) noexcept
{
    auto phase = x * 0.25f + 0.25f;
    phase -= std::floor (phase);

    // The integral of a zero-mean periodic triangle is itself periodic, so this
    // is continuous across the wrap and safe to difference sample to sample.
    return phase < 0.5f ? -4.0f * phase + 8.0f * phase * phase
                        : 12.0f * phase - 8.0f * phase * phase - 4.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstWavefolderAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 30.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bias, versionHint }, "Symmetry",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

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

MyFirstWavefolderAudioProcessor::MyFirstWavefolderAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    driveParameter  = apvts.getRawParameterValue (ParamIDs::drive);
    biasParameter   = apvts.getRawParameterValue (ParamIDs::bias);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstWavefolderAudioProcessor::~MyFirstWavefolderAudioProcessor() = default;

//==============================================================================
void MyFirstWavefolderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDrive.reset (sampleRate, rampSeconds);
    smoothedBias.reset (sampleRate, rampSeconds);
    smoothedOutput.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedDrive.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedBias.setCurrentAndTargetValue (biasParameter->load() * 0.01f);
    smoothedOutput.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    // A session saved with bypass engaged must start dry instead of ramping
    // down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // 2 Hz removes the DC that an asymmetric fold creates without touching the
    // audible band.
    dcCoefficient = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * 2.0 / sampleRate);

    channelState = {};
}

void MyFirstWavefolderAudioProcessor::releaseResources()
{
}

bool MyFirstWavefolderAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstWavefolderAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstWavefolderAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstWavefolderAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedDrive.setTargetValue (juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedBias.setTargetValue (biasParameter->load() * 0.01f);
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto activeChannels = juce::jmin (numChannels, (int) channelState.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto drive = smoothedDrive.getNextValue();
        const auto bias = smoothedBias.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < activeChannels; ++channel)
        {
            auto& state = channelState[(size_t) channel];

            const auto input = buffer.getSample (channel, sample);
            const auto driven = drive * (input + bias);

            // First-order antiderivative anti-aliasing: the secant of the
            // antiderivative is the average of the curve over the step, which
            // suppresses the aliasing a bare fold would generate.
            const auto delta = driven - state.previousInput;

            const auto folded = std::abs (delta) > 1.0e-4f
                                    ? (foldAntiderivative (driven)
                                           - foldAntiderivative (state.previousInput)) / delta
                                    : foldShape (0.5f * (driven + state.previousInput));

            state.previousInput = driven;

            const auto dcBlocked = folded - state.dcInput + dcCoefficient * state.dcOutput;
            state.dcInput = folded;
            state.dcOutput = dcBlocked;

            const auto processed = dcBlocked * outputGain;

            // Exact endpoints keep 0 % mix and bypass bit-transparent.
            const auto output = wet >= 1.0f ? processed
                              : wet <= 0.0f ? input
                                            : input + wet * (processed - input);

            buffer.setSample (channel, sample, output);
        }
    }
}

//==============================================================================
float MyFirstWavefolderAudioProcessor::getDriveGain() const noexcept
{
    return juce::Decibels::decibelsToGain (driveParameter->load());
}

float MyFirstWavefolderAudioProcessor::getBias() const noexcept
{
    return biasParameter->load() * 0.01f;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstWavefolderAudioProcessor::createEditor()
{
    return new MyFirstWavefolderAudioProcessorEditor (*this);
}

bool MyFirstWavefolderAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstWavefolderAudioProcessor::getName() const
{
    return "MyFirstWavefolder";
}

bool MyFirstWavefolderAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstWavefolderAudioProcessor::producesMidi() const { return false; }
bool MyFirstWavefolderAudioProcessor::isMidiEffect() const { return false; }
double MyFirstWavefolderAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstWavefolderAudioProcessor::getNumPrograms() { return 1; }
int MyFirstWavefolderAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstWavefolderAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstWavefolderAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstWavefolderAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstWavefolderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstWavefolderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstWavefolderAudioProcessor();
}
