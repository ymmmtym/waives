#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // The FET circuit has no threshold control: the input drive decides how
    // hard the fixed detector threshold is hit.
    constexpr float fixedThresholdDb = -18.0f;
    constexpr float kneeDb = 6.0f;

    constexpr int retuneInterval = 32;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    float ratioForIndex (int index) noexcept
    {
        constexpr float ratios[] = { 4.0f, 8.0f, 12.0f, 20.0f };
        return ratios[(size_t) juce::jlimit (0, 3, index)];
    }

    float gainReductionForLevel (float levelDb, float ratio) noexcept
    {
        const auto over = levelDb - fixedThresholdDb;

        if (over <= -0.5f * kneeDb)
            return 0.0f;

        if (over >= 0.5f * kneeDb)
            return over * (1.0f - 1.0f / ratio);

        const auto kneePosition = over + 0.5f * kneeDb;
        return (1.0f - 1.0f / ratio) * kneePosition * kneePosition / (2.0f * kneeDb);
    }

    // A fixed precision keeps the text stable across a round trip; a
    // magnitude-dependent one flips at the threshold.
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 2) + " ms";
    }

    float parseMilliseconds (const juce::String& text) { return text.getFloatValue(); }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 1) + " Hz"; }
    float parseHertz (const juce::String& text) { return text.getFloatValue(); }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFETCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::input, versionHint }, "Input",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::StringArray { "4 : 1", "8 : 1", "12 : 1", "20 : 1" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.02f, 20.0f, 1.0f), 1.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (50.0f, 1000.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain",
        makeLogRange (20.0f, 500.0f, 100.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFETCompressorAudioProcessor::MyFirstFETCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    inputParameter     = apvts.getRawParameterValue (ParamIDs::input);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    sidechainParameter = apvts.getRawParameterValue (ParamIDs::sidechain);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFETCompressorAudioProcessor::~MyFirstFETCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstFETCompressorAudioProcessor::updateDetectorCoefficients (double sampleRate,
                                                                    float attackMs,
                                                                    float releaseMs,
                                                                    float sidechainHz) noexcept
{
    constexpr double minimumAttackSeconds = 0.00002;

    const auto attackSeconds = juce::jmax (minimumAttackSeconds, (double) attackMs * 0.001);
    // A deep gain reduction drags the release out, which is what makes the FET
    // feel like it lets go in stages after a loud transient.
    const auto releaseScale = 1.0 + 2.0 * juce::jlimit (0.0f, 1.0f, lastGainReductionDb / 12.0f);
    const auto releaseSeconds = juce::jmax (0.05, (double) releaseMs * 0.001 * releaseScale);

    attackCoefficient = (float) std::exp (-1.0 / (attackSeconds * sampleRate));
    releaseCoefficient = (float) std::exp (-1.0 / (releaseSeconds * sampleRate));

    const auto coefficients = waives::dsp::highPass (sampleRate, (double) sidechainHz, 0.707);

    for (auto& filter : detectorHighPass)
        filter.setCoefficients (coefficients);
}

void MyFirstFETCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double smoothingSeconds = 0.02;

    smoothedInputGain.reset (sampleRate, smoothingSeconds);
    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);
    smoothedAttackMs.reset (sampleRate, smoothingSeconds);
    smoothedReleaseMs.reset (sampleRate, smoothingSeconds);
    smoothedSidechainHz.reset (sampleRate, smoothingSeconds);

    smoothedInputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (inputParameter->load()));
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
    smoothedAttackMs.setCurrentAndTargetValue (attackParameter->load());
    smoothedReleaseMs.setCurrentAndTargetValue (releaseParameter->load());
    smoothedSidechainHz.setCurrentAndTargetValue (sidechainParameter->load());

    for (auto& filter : detectorHighPass)
        filter.reset();

    envelope = 0.0f;
    lastGainReductionDb = 0.0f;
    gainReductionDb.store (0.0f);

    updateDetectorCoefficients (sampleRate, attackParameter->load(),
                                releaseParameter->load(), sidechainParameter->load());
}

void MyFirstFETCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstFETCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFETCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFETCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFETCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto ratio = ratioForIndex ((int) std::lround (ratioParameter->load()));

    smoothedInputGain.setTargetValue (juce::Decibels::decibelsToGain (inputParameter->load()));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);
    smoothedAttackMs.setTargetValue (attackParameter->load());
    smoothedReleaseMs.setTargetValue (releaseParameter->load());
    smoothedSidechainHz.setTargetValue (sidechainParameter->load());

    const auto detectorChannels = juce::jmin (2, numChannels);
    auto blockPeakGainReduction = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto inputGain = smoothedInputGain.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto mix = smoothedMix.getNextValue();
        const auto wet = smoothedWet.getNextValue();
        const auto attackMs = smoothedAttackMs.getNextValue();
        const auto releaseMs = smoothedReleaseMs.getNextValue();
        const auto sidechainHz = smoothedSidechainHz.getNextValue();

        if (sample % retuneInterval == 0)
            updateDetectorCoefficients (sampleRate, attackMs, releaseMs, sidechainHz);

        std::array<float, 2> driven { 0.0f, 0.0f };
        auto rectified = 0.0f;

        for (int channel = 0; channel < detectorChannels; ++channel)
        {
            driven[(size_t) channel] = buffer.getSample (channel, sample) * inputGain;
            const auto sidechainSample = detectorHighPass[(size_t) channel]
                                             .processSample (driven[(size_t) channel]);
            rectified = juce::jmax (rectified, std::abs (sidechainSample));
        }

        const auto coefficient = rectified > envelope ? attackCoefficient : releaseCoefficient;
        envelope = coefficient * envelope + (1.0f - coefficient) * rectified;

        const auto levelDb = juce::Decibels::gainToDecibels (envelope, -120.0f);
        const auto gainReduction = gainReductionForLevel (levelDb, ratio);

        lastGainReductionDb = gainReduction;
        blockPeakGainReduction = juce::jmax (blockPeakGainReduction, gainReduction);

        const auto wetGain = juce::Decibels::decibelsToGain (-gainReduction) * outputGain;
        const auto blend = wet * mix;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto drivenSample = channel < detectorChannels
                                          ? driven[(size_t) channel]
                                          : dry * inputGain;
            const auto wetSample = drivenSample * wetGain;

            buffer.setSample (channel, sample, dry + blend * (wetSample - dry));
        }
    }

    gainReductionDb.store (juce::jmax (gainReductionDb.load(), blockPeakGainReduction));
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFETCompressorAudioProcessor::createEditor()
{
    return new MyFirstFETCompressorAudioProcessorEditor (*this);
}

bool MyFirstFETCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFETCompressorAudioProcessor::getName() const
{
    return "MyFirstFETCompressor";
}

bool MyFirstFETCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFETCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstFETCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFETCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstFETCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFETCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFETCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFETCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFETCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFETCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFETCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFETCompressorAudioProcessor();
}
