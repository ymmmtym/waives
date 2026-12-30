#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Iron core resonance sits well below the audio band of interest; lifting
    // 45 Hz is what makes a transformer sound "heavy" rather than just dirty.
    constexpr double coreResonanceHz = 45.0;
    constexpr double coreResonanceSlope = 0.7;

    // Narrow enough to stay below the audio band, so the blocker cannot be
    // heard while it removes the offset of the asymmetric curve.
    constexpr double dcBlockerHz = 8.0;

    // Damping sweeps the leakage-inductance roll-off from wide open to a dull
    // 2 kHz.
    constexpr double widestDampingHz = 20000.0;
    constexpr double darkestDampingHz = 2000.0;

    constexpr float saturationBias = 0.4f;

    constexpr double rampSeconds = 0.02;

    // Coefficients are refreshed at this spacing, which keeps the audio thread
    // free of per-sample transcendentals while still following the smoother.
    constexpr int retuneInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTransformerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::character, versionHint }, "Character",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::weight, versionHint }, "Weight",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTransformerAudioProcessor::MyFirstTransformerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    driveParameter     = apvts.getRawParameterValue (ParamIDs::drive);
    characterParameter = apvts.getRawParameterValue (ParamIDs::character);
    weightParameter    = apvts.getRawParameterValue (ParamIDs::weight);
    dampingParameter   = apvts.getRawParameterValue (ParamIDs::damping);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    evenOffset = std::tanh (saturationBias);
    evenScale  = 1.0f / (1.0f - evenOffset * evenOffset);
}

MyFirstTransformerAudioProcessor::~MyFirstTransformerAudioProcessor() = default;

//==============================================================================
void MyFirstTransformerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // The chain is minimum phase with no look-ahead, so the host has nothing to
    // compensate.
    setLatencySamples (0);

    for (auto& filter : weightFilter)
        filter.reset();

    for (auto& filter : dampingFilter)
        filter.reset();

    dcInputState.fill (0.0f);
    dcOutputState.fill (0.0f);

    dcCoefficient = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                      * dcBlockerHz / juce::jmax (1.0, sampleRate));

    smoothedDriveGain.reset (sampleRate, rampSeconds);
    smoothedEven.reset (sampleRate, rampSeconds);
    smoothedWeight.reset (sampleRate, rampSeconds);
    smoothedDamping.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedDriveGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedEven.setCurrentAndTargetValue (characterParameter->load() * 0.01f);
    smoothedWeight.setCurrentAndTargetValue (weightParameter->load());
    smoothedDamping.setCurrentAndTargetValue (dampingParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    retune (weightParameter->load(), dampingParameter->load() * 0.01f);
}

void MyFirstTransformerAudioProcessor::releaseResources()
{
}

bool MyFirstTransformerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTransformerAudioProcessor::retune (float weightDb, float dampingPercent)
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto weightCoefficients = waives::dsp::lowShelf (sampleRate, coreResonanceHz,
                                                           (double) weightDb, coreResonanceSlope);

    // Exponential sweep keeps the knob useful across the whole range instead
    // of spending most of it between 15 kHz and 20 kHz.
    const auto dampingRatio = std::pow (darkestDampingHz / widestDampingHz,
                                        (double) juce::jlimit (0.0f, 1.0f, dampingPercent));
    const auto cutoff = widestDampingHz * dampingRatio;

    const auto dampingCoefficients = waives::dsp::lowPass (sampleRate, cutoff, 0.707);

    for (auto& filter : weightFilter)
        filter.setCoefficients (weightCoefficients);

    for (auto& filter : dampingFilter)
        filter.setCoefficients (dampingCoefficients);
}

//==============================================================================
void MyFirstTransformerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTransformerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTransformerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedDriveGain.setTargetValue (
        juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedEven.setTargetValue (characterParameter->load() * 0.01f);
    smoothedWeight.setTargetValue (weightParameter->load());
    smoothedDamping.setTargetValue (dampingParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    for (int start = 0; start < numSamples; start += retuneInterval)
    {
        const auto length = juce::jmin (retuneInterval, numSamples - start);

        retune (smoothedWeight.getCurrentValue(), smoothedDamping.getCurrentValue());

        for (int i = 0; i < length; ++i)
        {
            const auto driveGain = smoothedDriveGain.getNextValue();
            const auto evenAmount = smoothedEven.getNextValue();
            const auto wet = smoothedWet.getNextValue();
            const auto outputGain = smoothedOutputGain.getNextValue();

            smoothedWeight.skip (1);
            smoothedDamping.skip (1);

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto input = buffer.getSample (channel, start + i);
                const auto shaped = shapeSample (input * driveGain, evenAmount);

                // The biased curve is symmetric about neither side, so it puts
                // a DC offset into the signal that would otherwise eat
                // headroom further down the chain.
                const auto blocked = shaped - dcInputState[(size_t) channel]
                                     + dcCoefficient * dcOutputState[(size_t) channel];
                dcInputState[(size_t) channel] = shaped;
                dcOutputState[(size_t) channel] = blocked;

                auto coloured = weightFilter[(size_t) channel].processSample (blocked);
                coloured = dampingFilter[(size_t) channel].processSample (coloured);

                buffer.setSample (channel, start + i,
                                  input * (1.0f - wet) + coloured * wet * outputGain);
            }
        }
    }
}

float MyFirstTransformerAudioProcessor::shapeSample (float sample, float evenAmount) const noexcept
{
    // Symmetric tanh gives the odd harmonics; the biased version shifts the
    // waveform up so the positive half compresses sooner and the second
    // harmonic appears. Both curves are normalised to unity slope at zero, so
    // Character only changes the harmonic balance, not the level.
    const auto odd = std::tanh (sample);
    const auto even = (std::tanh (sample + saturationBias) - evenOffset) * evenScale;

    return odd + evenAmount * (even - odd);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTransformerAudioProcessor::createEditor()
{
    return new MyFirstTransformerAudioProcessorEditor (*this);
}

bool MyFirstTransformerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTransformerAudioProcessor::getName() const
{
    return "MyFirstTransformer";
}

bool MyFirstTransformerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTransformerAudioProcessor::producesMidi() const { return false; }
bool MyFirstTransformerAudioProcessor::isMidiEffect() const { return false; }

double MyFirstTransformerAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstTransformerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTransformerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTransformerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTransformerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTransformerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTransformerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTransformerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTransformerAudioProcessor();
}
