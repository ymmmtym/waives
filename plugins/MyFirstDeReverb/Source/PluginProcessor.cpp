#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int decimals)
    {
        return juce::String (db, decimals) + " dB";
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 1 : 0) + " ms";
    }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 1000.0f)
            return juce::String (hertz / 1000.0f, 2) + " kHz";

        return juce::String (hertz, 0) + " Hz";
    }

    // The display switches to kHz, so the parser has to undo that scale or
    // "1.04 kHz" comes back as 1.04 Hz.
    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.containsIgnoreCase ("k"))
            return trimmed.getFloatValue() * 1000.0f;

        return trimmed.getFloatValue();
    }

    constexpr double rampSeconds = 0.02;

    // The direct follower has to catch a transient in a millisecond or the first
    // edge of a syllable is gated; the memory follower is long enough to still
    // hold the level of a transient once its tail has decayed.
    constexpr float directAttackSeconds  = 0.001f;
    constexpr float memoryAttackSeconds  = 0.040f;
    constexpr float memoryReleaseSeconds = 1.2f;

    // Opening the gate back up quickly keeps a new transient from being cut;
    // closing it follows the Speed control, which is what decides how much of
    // the tail survives.
    constexpr float openSeconds = 0.003f;

    constexpr float silenceFloor = 1.0e-7f;   // -140 dBFS
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 36.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        juce::NormalisableRange<float> { 10.0f, 500.0f, 1.0f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::focus, versionHint }, "Focus",
        juce::NormalisableRange<float> { 50.0f, 4000.0f, 1.0f, 0.35f }, 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([](float percent, int)
                                          {
                                              return juce::String (percent, 1) + " %";
                                          })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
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
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    depthParameter       = apvts.getRawParameterValue (ParamIDs::depth);
    speedParameter       = apvts.getRawParameterValue (ParamIDs::speed);
    focusParameter       = apvts.getRawParameterValue (ParamIDs::focus);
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

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    detectorFilter.reset();
    direct      = 0.0f;
    memory      = 0.0f;
    reductionDb = 0.0f;
    currentReductionDb.store (0.0f, std::memory_order_relaxed);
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
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    const auto sensitivityDb = sensitivityParameter->load();
    const auto maxReductionDb = juce::jmax (0.0f, depthParameter->load());
    const auto speedSeconds  = juce::jmax (0.005f, speedParameter->load() * 0.001f);

    const auto attackCoefficient = [sampleRate] (float seconds)
    {
        return 1.0f - (float) std::exp (-1.0 / ((double) seconds * sampleRate));
    };

    const auto directAttack  = attackCoefficient (directAttackSeconds);
    const auto directRelease = attackCoefficient (speedSeconds);
    const auto memoryAttack  = attackCoefficient (memoryAttackSeconds);
    const auto memoryRelease = attackCoefficient (memoryReleaseSeconds);
    const auto openRate      = attackCoefficient (openSeconds);
    const auto closeRate     = attackCoefficient (speedSeconds);

    detectorFilter.setCoefficients (
        waives::dsp::highPass (sampleRate, (double) focusParameter->load(), 0.707));

    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto inverseChannels = 1.0f / (float) numChannels;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // One detector for all channels keeps the stereo image intact: the tail
        // of a wide reverb must be shortened on both sides by the same amount.
        float mono = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            mono += buffer.getSample (channel, sample);

        const auto detected = std::abs (detectorFilter.processSample (mono * inverseChannels));

        direct += (detected - direct) * (detected > direct ? directAttack : directRelease);
        memory += (detected - memory) * (detected > memory ? memoryAttack : memoryRelease);

        const auto directDb = 20.0f * std::log10 (juce::jmax (direct, silenceFloor));
        const auto memoryDb = 20.0f * std::log10 (juce::jmax (memory, silenceFloor));

        // How far the sound arriving now sits below the level of the last few
        // hundred milliseconds: that gap is the ambience tail.
        const auto gapDb = juce::jmax (0.0f, memoryDb - directDb);

        // Sensitivity is 0 .. -24 dB, so it is the size of the gap that has to
        // be exceeded: 0 dB gates on any gap, -24 dB only on a deep one.
        const auto overDb = gapDb + sensitivityDb;
        const auto target = overDb > 0.0f ? juce::jmin (maxReductionDb, overDb) : 0.0f;

        reductionDb += (target - reductionDb) * (target > reductionDb ? closeRate : openRate);

        const auto gain       = reductionDb > 0.0f ? std::pow (10.0f, reductionDb * -0.05f) : 1.0f;
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = dry * gain * outputGain;
            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));
        }
    }

    currentReductionDb.store (reductionDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeReverbAudioProcessor::createEditor()
{
    return new MyFirstDeReverbAudioProcessorEditor (*this);
}

bool MyFirstDeReverbAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstDeReverbAudioProcessor::getName() const
{
    return "MyFirstDeReverb";
}

bool MyFirstDeReverbAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstDeReverbAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstDeReverbAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstDeReverbAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstDeReverbAudioProcessor::getNumPrograms()
{
    return 1;
}

int MyFirstDeReverbAudioProcessor::getCurrentProgram()
{
    return 0;
}

void MyFirstDeReverbAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String MyFirstDeReverbAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return {};
}

void MyFirstDeReverbAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstDeReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    const std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void MyFirstDeReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeReverbAudioProcessor();
}
