#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 1) + " ms"; }

    // Smoothing of the magnitude follower. Short enough to follow a note, long
    // enough that the waveform ripple of the ratio stays under a decibel.
    constexpr double envelopeSeconds = 0.015;
    constexpr double gainSmoothingSeconds = 0.020;

    // Longest Tail the history buffer has to hold.
    constexpr double maximumTailSeconds = 0.8;

    // Full attenuation at Amount 100 %.
    constexpr float maximumReductionDb = 30.0f;

    // How much decay across the Tail window counts as fully reverberant.
    constexpr float referenceDecayDb = 12.0f;

    // Below this the follower output is flushed to zero instead of decaying
    // into denormals over a long silence.
    constexpr float envelopeFloor = 1.0e-12f;

    // The presence factor keeps the detector from acting on the noise floor,
    // where the ratio between the two envelopes is meaningless.
    constexpr float presenceLevel = 1.0e-4f;   // -80 dBFS

    float onePoleCoefficient (double seconds, double sampleRate) noexcept
    {
        return (float) std::exp (-1.0 / juce::jmax (1.0e-6, seconds * sampleRate));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tail, versionHint }, "Tail",
        juce::NormalisableRange<float> { 50.0f, 800.0f, 0.1f, 0.5f }, 300.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDeReverbAudioProcessor::MyFirstDeReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter      = apvts.getRawParameterValue (ParamIDs::amount);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    tailParameter        = apvts.getRawParameterValue (ParamIDs::tail);
    mixParameter         = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter      = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDeReverbAudioProcessor::~MyFirstDeReverbAudioProcessor() = default;

//==============================================================================
void MyFirstDeReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // The host may prepare with more channels than the layout advertises.
    const auto numChannels = juce::jmax (1, getTotalNumOutputChannels());

    detectors.assign ((size_t) numChannels, Detector {});

    historySize = (int) std::ceil (maximumTailSeconds * juce::jmax (1.0, sampleRate)) + 2;
    envelopeHistory.assign ((size_t) (historySize * numChannels), 0.0f);
    historyWrite = 0;

    envelopeCoef = onePoleCoefficient (envelopeSeconds, sampleRate);
    gainSmoothCoef = onePoleCoefficient (gainSmoothingSeconds, sampleRate);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedAmount.reset (sampleRate, rampSeconds);

    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedAmount.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));

    for (auto& detector : detectors)
        detector.reset();
}

void MyFirstDeReverbAudioProcessor::releaseResources()
{
}

bool MyFirstDeReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDeReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDeReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDeReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0 || historySize <= 1)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedWet.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedAmount.setTargetValue (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));

    // Sensitivity moves the decay that already counts as a tail: 0 % only
    // touches a fast collapse, 100 % reacts to a slow one.
    const auto sensitivity = juce::jlimit (0.0f, 1.0f, sensitivityParameter->load() * 0.01f);
    const auto thresholdDb = 8.0f - 7.5f * sensitivity;
    const auto thresholdLinear = std::pow (10.0f, -thresholdDb * 0.05f);
    const auto referenceLinear = std::pow (10.0f, -(thresholdDb + referenceDecayDb) * 0.05f);
    const auto span = juce::jmax (1.0e-6f, thresholdLinear - referenceLinear);

    const auto tailSeconds = juce::jlimit (0.05f, 0.8f, tailParameter->load() * 0.001f);
    const auto tailSamples = juce::jlimit (1, historySize - 1,
                                           (int) std::lround (tailSeconds * sampleRate));

    const auto historyChannels = (int) (envelopeHistory.size() / (size_t) juce::jmax (1, historySize));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet        = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto amount     = smoothedAmount.getNextValue();

        const auto readIndex = (historyWrite + historySize - tailSamples) % historySize;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& detector = detectors[(size_t) channel];

            const auto dry = buffer.getSample (channel, sample);
            const auto magnitude = std::abs (dry);

            detector.envelope = envelopeCoef * detector.envelope
                                + (1.0f - envelopeCoef) * magnitude;

            if (detector.envelope < envelopeFloor)
                detector.envelope = 0.0f;

            // The envelope one Tail ago still carries the level of the direct
            // sound. A steady note keeps the same level, so the ratio stays at
            // one; a reverb tail has already fallen by the time it is compared.
            const auto hasHistory = channel < historyChannels;
            const auto previous = hasHistory
                                      ? envelopeHistory[(size_t) (channel * historySize + readIndex)]
                                      : detector.envelope;
            const auto ratio = detector.envelope / (previous + 1.0e-9f);

            const auto ambience = juce::jlimit (0.0f, 1.0f, (thresholdLinear - ratio) / span);
            const auto presence = juce::jlimit (0.0f, 1.0f, detector.envelope / presenceLevel);
            const auto reductionDb = amount * maximumReductionDb * ambience * presence;
            const auto targetGain = std::pow (10.0f, -reductionDb * 0.05f);

            detector.gain = gainSmoothCoef * detector.gain + (1.0f - gainSmoothCoef) * targetGain;

            if (hasHistory)
                envelopeHistory[(size_t) (channel * historySize + historyWrite)] = detector.envelope;

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + dry * detector.gain * wet * outputGain);
        }

        historyWrite = (historyWrite + 1) % historySize;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeReverbAudioProcessor::createEditor()
{
    return new MyFirstDeReverbAudioProcessorEditor (*this);
}

bool MyFirstDeReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDeReverbAudioProcessor::getName() const
{
    return "MyFirstDeReverb";
}

bool MyFirstDeReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDeReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstDeReverbAudioProcessor::isMidiEffect() const { return false; }

// The detector adds no delay and stores no audio, so nothing rings on.
double MyFirstDeReverbAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDeReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDeReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDeReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDeReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDeReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDeReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDeReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeReverbAudioProcessor();
}
