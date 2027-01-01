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

    // Auto gain normalises to this nominal peak, so turning drive up changes
    // the texture without changing how loud that part of the image reads.
    constexpr float autoGainReference = 0.5f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideSaturatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midDrive, versionHint }, "Mid Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sideDrive, versionHint }, "Side Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::character, versionHint }, "Character",
        juce::StringArray { "Soft", "Tape", "Tube" }, soft));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::autoGain, versionHint }, "Auto Gain", false));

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

MyFirstMidSideSaturatorAudioProcessor::MyFirstMidSideSaturatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midDriveParameter  = apvts.getRawParameterValue (ParamIDs::midDrive);
    sideDriveParameter = apvts.getRawParameterValue (ParamIDs::sideDrive);
    characterParameter = apvts.getRawParameterValue (ParamIDs::character);
    toneParameter      = apvts.getRawParameterValue (ParamIDs::tone);
    autoGainParameter  = apvts.getRawParameterValue (ParamIDs::autoGain);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    // useIntegerLatency adds the fractional delay the IIR stages need, so the
    // latency the host compensates is the latency the signal actually gets.
    oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
}

MyFirstMidSideSaturatorAudioProcessor::~MyFirstMidSideSaturatorAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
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

    // The nonlinear stage runs at twice the session rate, so its smoothers are
    // advanced at that rate to keep the same real-time ramp.
    smoothedMidGain.reset (sampleRate * 2.0, rampSeconds);
    smoothedSideGain.reset (sampleRate * 2.0, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedMidGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load()));
    smoothedSideGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (sideDriveParameter->load()));
    smoothedTone.setCurrentAndTargetValue (toneParameter->load());
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
}

void MyFirstMidSideSaturatorAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideSaturatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideSaturatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideSaturatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    smoothedMidGain.setTargetValue (
        juce::Decibels::decibelsToGain (midDriveParameter->load()));
    smoothedSideGain.setTargetValue (
        juce::Decibels::decibelsToGain (sideDriveParameter->load()));
    smoothedTone.setTargetValue (toneParameter->load());
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto characterIndex = juce::jlimit ((int) soft, (int) tube,
                                             (int) std::lround (characterParameter->load()));
    const auto automaticGain = autoGainParameter->load() > 0.5f;

    for (int start = 0; start < numSamples; start += maximumBlockSize)
    {
        const auto length = juce::jmin (maximumBlockSize, numSamples - start);
        processChunk (buffer, start, length, numChannels, characterIndex, automaticGain);
    }
}

void MyFirstMidSideSaturatorAudioProcessor::processChunk (juce::AudioBuffer<float>& buffer,
                                                          int start,
                                                          int length,
                                                          int numChannels,
                                                          int characterIndex,
                                                          bool automaticGain)
{
    // The resampler needs a fixed channel count. A mono session is duplicated
    // into the second channel, which makes the side signal exactly zero.
    for (int channel = 0; channel < 2; ++channel)
    {
        const auto sourceChannel = channel < numChannels ? channel : 0;
        wetBuffer.copyFrom (channel, 0, buffer, sourceChannel, start, length);
    }

    auto block = juce::dsp::AudioBlock<float> (wetBuffer).getSubBlock (0, (size_t) length);
    auto upsampled = oversampler->processSamplesUp (block);

    const auto upsampledLength = (int) upsampled.getNumSamples();
    auto* left  = upsampled.getChannelPointer (0);
    auto* right = upsampled.getChannelPointer (1);

    const auto dcCoefficient = (float) (1.0 - 2.0 * juce::MathConstants<double>::pi
                                              * dcBlockerHz
                                              / juce::jmax (1.0, currentSampleRate.load() * 2.0));

    for (int i = 0; i < upsampledLength; ++i)
    {
        const auto midGain  = smoothedMidGain.getNextValue();
        const auto sideGain = smoothedSideGain.getNextValue();

        auto mid  = applyCurve ((left[i] + right[i]) * 0.5f, midGain, characterIndex, automaticGain);
        auto side = applyCurve ((left[i] - right[i]) * 0.5f, sideGain, characterIndex, automaticGain);

        if (characterIndex == tube)
        {
            // The asymmetric curve has a DC component; remove it from each half
            // so the decode cannot turn an offset into a common-mode one.
            const auto blockedMid = mid - dcInputState[0] + dcCoefficient * dcOutputState[0];
            dcInputState[0] = mid;
            dcOutputState[0] = blockedMid;
            mid = blockedMid;

            const auto blockedSide = side - dcInputState[1] + dcCoefficient * dcOutputState[1];
            dcInputState[1] = side;
            dcOutputState[1] = blockedSide;
            side = blockedSide;
        }

        left[i]  = mid + side;
        right[i] = mid - side;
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

float MyFirstMidSideSaturatorAudioProcessor::saturateSample (float sample, int characterIndex) noexcept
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

float MyFirstMidSideSaturatorAudioProcessor::applyCurve (float sample, float driveGain,
                                                        int characterIndex,
                                                        bool automaticGain) noexcept
{
    const auto excess = driveGain - 1.0f;

    // Zero drive must be a genuine identity: the shaped branch is faded in with
    // the gain, and the early out keeps the transfer bit-exact at the bottom of
    // the range instead of leaving a tanh() kink.
    if (excess <= 1.0e-6f)
        return sample;

    const auto driven = saturateSample (sample * driveGain, characterIndex);

    auto compensation = 1.0f;

    if (automaticGain)
    {
        const auto reference = saturateSample (autoGainReference * driveGain, characterIndex);
        compensation = reference > 1.0e-6f ? autoGainReference / reference : 1.0f;
    }

    const auto blend = 1.0f - 1.0f / driveGain;

    return sample + blend * (driven * compensation - sample);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideSaturatorAudioProcessor::createEditor()
{
    return new MyFirstMidSideSaturatorAudioProcessorEditor (*this);
}

bool MyFirstMidSideSaturatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideSaturatorAudioProcessor::getName() const
{
    return "MyFirstMidSideSaturator";
}

bool MyFirstMidSideSaturatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideSaturatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideSaturatorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMidSideSaturatorAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstMidSideSaturatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideSaturatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideSaturatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideSaturatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideSaturatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideSaturatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideSaturatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideSaturatorAudioProcessor();
}
