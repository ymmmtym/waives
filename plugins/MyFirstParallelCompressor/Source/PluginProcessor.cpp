#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return milliseconds < 10.0f ? juce::String (milliseconds, 2) + " ms"
                                    : juce::String (milliseconds, 1) + " ms";
    }
    juce::String formatRatio (float ratio, int) { return juce::String (ratio, 1) + " : 1"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // Attack and release are read at this interval rather than per sample; 32
    // samples at 48 kHz is under a millisecond, far below any of the times.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstParallelCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        makeLogRange (1.5f, 20.0f, 6.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 50.0f, 3.0f), 1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 1000.0f, 200.0f), 150.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highPass, versionHint }, "Wet high pass",
        makeLogRange (20.0f, 400.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crush, versionHint }, "Crush",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::wetGain, versionHint }, "Wet gain",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::listen, versionHint }, "Listen",
        juce::StringArray { "Blend", "Compressed", "Delta" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstParallelCompressorAudioProcessor::MyFirstParallelCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    highPassParameter  = apvts.getRawParameterValue (ParamIDs::highPass);
    crushParameter     = apvts.getRawParameterValue (ParamIDs::crush);
    wetGainParameter   = apvts.getRawParameterValue (ParamIDs::wetGain);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    listenParameter    = apvts.getRawParameterValue (ParamIDs::listen);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstParallelCompressorAudioProcessor::~MyFirstParallelCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstParallelCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedThreshold.reset (sampleRate, smoothingSeconds);
    smoothedRatio.reset (sampleRate, smoothingSeconds);
    smoothedKnee.reset (sampleRate, smoothingSeconds);
    smoothedAttack.reset (sampleRate, smoothingSeconds);
    smoothedRelease.reset (sampleRate, smoothingSeconds);
    smoothedHighPass.reset (sampleRate, smoothingSeconds);
    smoothedCrush.reset (sampleRate, smoothingSeconds);
    smoothedWetGain.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedThreshold.setCurrentAndTargetValue (thresholdParameter->load());
    smoothedRatio.setCurrentAndTargetValue (ratioParameter->load());
    smoothedKnee.setCurrentAndTargetValue (kneeParameter->load());
    smoothedAttack.setCurrentAndTargetValue (attackParameter->load());
    smoothedRelease.setCurrentAndTargetValue (releaseParameter->load());
    smoothedHighPass.setCurrentAndTargetValue (highPassParameter->load());
    smoothedCrush.setCurrentAndTargetValue (crushParameter->load() * 0.01f);
    smoothedWetGain.setCurrentAndTargetValue (wetGainParameter->load());
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    gainComputer.prepare (sampleRate);
    gainComputer.setBallistics (attackParameter->load(), releaseParameter->load());

    wetPath.prepare (sampleRate, 2);
    wetPath.setHighPass (highPassParameter->load());
    wetPath.setCrush (crushParameter->load() * 0.01f);

    gainReductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstParallelCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstParallelCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstParallelCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstParallelCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstParallelCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                               bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto stereo = numChannels > 1;
    const auto listen = juce::jlimit (0, 2, (int) std::lround (listenParameter->load()));

    smoothedThreshold.setTargetValue (thresholdParameter->load());
    smoothedRatio.setTargetValue (ratioParameter->load());
    smoothedKnee.setTargetValue (juce::jlimit (0.0f, 24.0f, kneeParameter->load()));
    smoothedAttack.setTargetValue (juce::jlimit (0.1f, 50.0f, attackParameter->load()));
    smoothedRelease.setTargetValue (juce::jlimit (20.0f, 1000.0f, releaseParameter->load()));
    smoothedHighPass.setTargetValue (juce::jlimit (20.0f, 400.0f, highPassParameter->load()));
    smoothedCrush.setTargetValue (juce::jlimit (0.0f, 1.0f, crushParameter->load() * 0.01f));
    smoothedWetGain.setTargetValue (juce::jlimit (-24.0f, 24.0f, wetGainParameter->load()));
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    auto blockReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto thresholdDb = smoothedThreshold.getNextValue();
        const auto ratio       = smoothedRatio.getNextValue();
        const auto kneeDb      = smoothedKnee.getNextValue();
        const auto attackMs    = smoothedAttack.getNextValue();
        const auto releaseMs   = smoothedRelease.getNextValue();
        const auto highPass    = smoothedHighPass.getNextValue();
        const auto crush       = smoothedCrush.getNextValue();
        const auto wetGainDb   = smoothedWetGain.getNextValue();
        const auto mix         = smoothedMix.getNextValue();
        const auto wet         = smoothedWet.getNextValue();

        if (sample % retuneInterval == 0)
        {
            gainComputer.setBallistics (attackMs, releaseMs);
            wetPath.setHighPass (highPass);
            wetPath.setCrush (crush);
        }

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = stereo ? buffer.getSample (1, sample) : dryLeft;

        // Stereo-linked detection: both channels get the same gain, so the
        // image does not shift when only one side is loud.
        const auto level = juce::jmax (std::abs (dryLeft), std::abs (dryRight));
        const auto gain = gainComputer.processGain (level, thresholdDb, ratio, kneeDb);

        blockReductionDb = juce::jmax (blockReductionDb, gainComputer.getGainReductionDb());

        const auto wetGain = juce::Decibels::decibelsToGain (wetGainDb) * gain;

        const auto wetLeft = wetPath.processSample (0, dryLeft) * wetGain;
        // In mono both sides are the same signal: processing it twice would step
        // channel 0's filter state twice per sample.
        const auto wetRight = stereo ? wetPath.processSample (1, dryRight) * wetGain : wetLeft;

        auto outLeft  = dryLeft;
        auto outRight = dryRight;

        if (listen == 1)
        {
            outLeft  = wetLeft;
            outRight = wetRight;
        }
        else if (listen == 2)
        {
            outLeft  = wetLeft  - dryLeft;
            outRight = wetRight - dryRight;
        }
        else
        {
            outLeft  = dryLeft  + mix * (wetLeft  - dryLeft);
            outRight = dryRight + mix * (wetRight - dryRight);
        }

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (stereo)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);
    }

    gainReductionDb.store (blockReductionDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstParallelCompressorAudioProcessor::createEditor()
{
    return new MyFirstParallelCompressorAudioProcessorEditor (*this);
}

bool MyFirstParallelCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstParallelCompressorAudioProcessor::getName() const
{
    return "MyFirstParallelCompressor";
}

bool MyFirstParallelCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstParallelCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstParallelCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstParallelCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstParallelCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstParallelCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstParallelCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstParallelCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstParallelCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstParallelCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstParallelCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstParallelCompressorAudioProcessor();
}
