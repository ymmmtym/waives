#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    enum Character { soft = 0, tape = 1, tube = 2 };

    // The tilt pivots around this corner: below it the low band is trimmed,
    // above it the high band is trimmed, and the two always sum back to unity
    // when Tone is centred.
    constexpr double toneCornerHz = 700.0;
    constexpr float maximumTiltDb = 6.0f;

    constexpr double rampSeconds = 0.02;

    // A short DC blocker for the asymmetric tube curve.
    constexpr double dcBlockerHz = 10.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSaturatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 36.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::character, versionHint }, "Character",
        juce::StringArray { "Soft", "Tape", "Tube" }, soft));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 1.0f }, 0.0f,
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

MyFirstSaturatorAudioProcessor::MyFirstSaturatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    driveParameter     = apvts.getRawParameterValue (ParamIDs::drive);
    characterParameter = apvts.getRawParameterValue (ParamIDs::character);
    toneParameter      = apvts.getRawParameterValue (ParamIDs::tone);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    // useIntegerLatency adds the fractional delay the IIR stages need, so the
    // latency the host compensates is the latency the signal actually gets.
    oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
}

MyFirstSaturatorAudioProcessor::~MyFirstSaturatorAudioProcessor() = default;

//==============================================================================
void MyFirstSaturatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    maximumBlockSize = juce::jmax (1, samplesPerBlock);

    oversampler->initProcessing ((size_t) maximumBlockSize);
    latencySamples = (int) std::lround (oversampler->getLatencyInSamples());
    setLatencySamples (latencySamples);

    wetBuffer.setSize (2, maximumBlockSize, false, true, false);

    // Room for the resampler latency plus one chunk. A host may pass a longer
    // block than it announced, so chunks are bounded by maximumBlockSize.
    dryDelayBuffer.setSize (2, latencySamples + maximumBlockSize + 4, false, true, false);
    dryDelayBuffer.clear();
    dryDelayWriteIndex = 0;

    toneLowState.fill (0.0f);
    dcInputState.fill (0.0f);
    dcOutputState.fill (0.0f);

    toneCoefficient = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                        * toneCornerHz / juce::jmax (1.0, sampleRate));

    // The nonlinear stage runs at twice the session rate, so its smoother is
    // advanced at that rate to keep the same real-time ramp.
    smoothedDriveGain.reset (sampleRate * 2.0, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedDriveGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedTone.setCurrentAndTargetValue (toneParameter->load());
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
}

void MyFirstSaturatorAudioProcessor::releaseResources()
{
}

bool MyFirstSaturatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSaturatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSaturatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSaturatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    smoothedTone.setTargetValue (toneParameter->load());
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto characterIndex = juce::jlimit ((int) soft, (int) tube,
                                             (int) std::lround (characterParameter->load()));

    for (int start = 0; start < numSamples; start += maximumBlockSize)
    {
        const auto length = juce::jmin (maximumBlockSize, numSamples - start);
        processChunk (buffer, start, length, numChannels, characterIndex);
    }
}

void MyFirstSaturatorAudioProcessor::processChunk (juce::AudioBuffer<float>& buffer,
                                                   int start,
                                                   int length,
                                                   int numChannels,
                                                   int characterIndex)
{
    // The resampler needs a fixed channel count. A mono session is duplicated
    // into the second channel so the same oversampler serves both layouts.
    for (int channel = 0; channel < 2; ++channel)
    {
        const auto sourceChannel = channel < numChannels ? channel : 0;
        wetBuffer.copyFrom (channel, 0, buffer, sourceChannel, start, length);
    }

    auto block = juce::dsp::AudioBlock<float> (wetBuffer).getSubBlock (0, (size_t) length);
    auto upsampled = oversampler->processSamplesUp (block);

    const auto upsampledLength = (int) upsampled.getNumSamples();
    const auto dcCoefficient = (float) (1.0 - 2.0 * juce::MathConstants<double>::pi
                                              * dcBlockerHz
                                              / juce::jmax (1.0, currentSampleRate.load() * 2.0));

    for (int i = 0; i < upsampledLength; ++i)
    {
        const auto driveGain = smoothedDriveGain.getNextValue();

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = upsampled.getChannelPointer ((size_t) channel);
            auto sample = saturateSample (samples[i] * driveGain, characterIndex);

            if (characterIndex == tube)
            {
                // The asymmetric curve has a DC component; remove it here so the
                // dry/wet sum cannot develop an offset.
                const auto blocked = sample - dcInputState[(size_t) channel]
                                     + dcCoefficient * dcOutputState[(size_t) channel];
                dcInputState[(size_t) channel] = sample;
                dcOutputState[(size_t) channel] = blocked;
                sample = blocked;
            }

            samples[i] = sample;
        }
    }

    oversampler->processSamplesDown (block);

    const auto ringSize = dryDelayBuffer.getNumSamples();

    for (int i = 0; i < length; ++i)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        // Tone is a tilt around the corner: positive brightens, negative
        // darkens, and centred gains are both unity so the band sum is the
        // untouched wet signal.
        const auto tiltDb = smoothedTone.getNextValue() * (maximumTiltDb / 100.0f);
        const auto lowGain = juce::Decibels::decibelsToGain (-tiltDb);
        const auto highGain = juce::Decibels::decibelsToGain (tiltDb);

        const auto readIndex = ringSize > 0
                                   ? (dryDelayWriteIndex + ringSize - latencySamples) % ringSize
                                   : 0;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, start + i);
            const auto dry = latencySamples == 0 || ringSize == 0
                                 ? input
                                 : dryDelayBuffer.getSample (channel, readIndex);

            if (ringSize > 0)
                dryDelayBuffer.setSample (channel, dryDelayWriteIndex, input);

            auto& low = toneLowState[(size_t) channel];
            const auto wetSample = wetBuffer.getSample (channel, i);
            low = low * toneCoefficient + wetSample * (1.0f - toneCoefficient);

            const auto toned = low * lowGain + (wetSample - low) * highGain;

            buffer.setSample (channel, start + i,
                              dry * (1.0f - wet) + toned * wet * outputGain);
        }

        if (ringSize > 0)
            dryDelayWriteIndex = (dryDelayWriteIndex + 1) % ringSize;
    }
}

float MyFirstSaturatorAudioProcessor::saturateSample (float sample, int characterIndex) noexcept
{
    switch (characterIndex)
    {
        case tape:
            // Cubic soft clip: unity for small signals, hard limit at +/-2/3.
            return std::clamp (sample - sample * sample * sample / 3.0f, -2.0f / 3.0f, 2.0f / 3.0f);

        case tube:
            // Asymmetric: the negative half compresses less, which adds the even
            // harmonics the DC blocker downstream removes.
            return sample >= 0.0f ? std::tanh (sample)
                                  : std::tanh (sample * 0.7f) / 0.7f;

        case soft:
        default:
            return std::tanh (sample);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSaturatorAudioProcessor::createEditor()
{
    return new MyFirstSaturatorAudioProcessorEditor (*this);
}

bool MyFirstSaturatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSaturatorAudioProcessor::getName() const
{
    return "MyFirstSaturator";
}

bool MyFirstSaturatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSaturatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstSaturatorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstSaturatorAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstSaturatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSaturatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSaturatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSaturatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSaturatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSaturatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSaturatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSaturatorAudioProcessor();
}
