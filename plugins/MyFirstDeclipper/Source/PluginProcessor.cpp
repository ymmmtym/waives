#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeclipperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -1.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::restore, versionHint }, "Restore",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDeclipperAudioProcessor::MyFirstDeclipperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    restoreParameter   = apvts.getRawParameterValue (ParamIDs::restore);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDeclipperAudioProcessor::~MyFirstDeclipperAudioProcessor() = default;

//==============================================================================
void MyFirstDeclipperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    preparedChannels = juce::jmax (1, getTotalNumOutputChannels());

    history.assign ((size_t) preparedChannels * historyLength, 0.0f);
    extended.assign ((size_t) historyLength + maxChunkSamples + 4, 0.0f);
    wetGain.assign ((size_t) maxChunkSamples, 1.0f);
    wetMix.assign ((size_t) maxChunkSamples, 0.0f);
    wetBuffer.setSize (preparedChannels, maxChunkSamples, false, true, false);

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // The host compensates this, so the delayed dry path stays aligned.
    setLatencySamples (lookaheadSamples);
}

void MyFirstDeclipperAudioProcessor::releaseResources()
{
}

bool MyFirstDeclipperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDeclipperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDeclipperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDeclipperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), preparedChannels);
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0 || preparedChannels <= 0)
        return;

    const auto thresholdLinear = juce::Decibels::decibelsToGain (thresholdParameter->load());
    const auto restoreAmount   = juce::jlimit (0.0f, 1.0f, restoreParameter->load() * 0.01f);

    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += maxChunkSamples)
    {
        const auto length = juce::jmin (maxChunkSamples, numSamples - chunkStart);

        // One smoothing step per sample, shared by every channel, so a stereo
        // fade is not twice as fast as a mono one.
        for (int i = 0; i < length; ++i)
        {
            wetGain[(size_t) i] = smoothedOutputGain.getNextValue();
            wetMix[(size_t) i]  = smoothedWet.getNextValue();
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* historyStart = history.data() + (size_t) channel * historyLength;

            std::copy (historyStart, historyStart + historyLength, extended.begin());
            std::copy (buffer.getReadPointer (channel, chunkStart),
                       buffer.getReadPointer (channel, chunkStart) + length,
                       extended.begin() + historyLength);

            const auto total = historyLength + length;
            auto* wet = wetBuffer.getWritePointer (channel);

            reconstructChunk (extended.data(), total, wet, length,
                              thresholdLinear, restoreAmount);

            auto* destination = buffer.getWritePointer (channel, chunkStart);

            for (int i = 0; i < length; ++i)
            {
                const auto dry      = extended[(size_t) (lookaheadSamples + i)];
                const auto wetValue = wet[i] * wetGain[(size_t) i];
                const auto mix      = wetMix[(size_t) i];

                destination[i] = wetValue * mix + dry * (1.0f - mix);
            }

            std::copy (extended.begin() + length, extended.begin() + length + historyLength, historyStart);
        }
    }
}

//==============================================================================
void MyFirstDeclipperAudioProcessor::reconstructChunk (const float* x, int totalSamples,
                                                       float* destination, int numOutputs,
                                                       float thresholdLinear,
                                                       float restoreAmount) const noexcept
{
    for (int i = 0; i < numOutputs; ++i)
        destination[i] = x[lookaheadSamples + i];

    int i = 0;

    while (i < numOutputs)
    {
        const auto j = lookaheadSamples + i;

        if (std::abs (x[j]) < thresholdLinear)
        {
            ++i;
            continue;
        }

        auto runStart = j;
        while (runStart > 0 && std::abs (x[runStart - 1]) >= thresholdLinear)
            --runStart;

        auto runEnd = j;
        while (runEnd + 1 < totalSamples && std::abs (x[runEnd + 1]) >= thresholdLinear)
            ++runEnd;

        const auto lastOutput = juce::jmin (numOutputs - 1, runEnd - lookaheadSamples);

        // Both neighbours have to be present for the curve to mean anything.
        if (runStart > 0 && runEnd + 1 < totalSamples)
        {
            const auto y0 = x[runStart - 1];
            const auto y1 = x[runEnd + 1];
            const auto m0 = runStart >= 2 ? x[runStart - 1] - x[runStart - 2] : 0.0f;
            const auto m1 = runEnd + 2 < totalSamples ? x[runEnd + 2] - x[runEnd + 1] : 0.0f;
            const auto span = (float) (runEnd - runStart + 2);

            for (int k = runStart; k <= runEnd; ++k)
            {
                const auto index = k - lookaheadSamples;

                if (index < 0 || index >= numOutputs)
                    continue;

                const auto t  = (float) (k - (runStart - 1)) / span;
                const auto t2 = t * t;
                const auto t3 = t2 * t;

                auto value = (2.0f * t3 - 3.0f * t2 + 1.0f) * y0
                             + (t3 - 2.0f * t2 + t) * m0 * span
                             + (-2.0f * t3 + 3.0f * t2) * y1
                             + (t3 - t2) * m1 * span;

                // A fit that changes sign or runs away is worse than the flat
                // top it replaces, so keep the original sample in that case.
                if (! std::isfinite (value) || std::signbit (value) != std::signbit (x[k]))
                    value = x[k];

                value = juce::jlimit (-4.0f, 4.0f, value);
                destination[index] = x[k] + restoreAmount * (value - x[k]);
            }
        }

        i = lastOutput + 1;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeclipperAudioProcessor::createEditor()
{
    return new MyFirstDeclipperAudioProcessorEditor (*this);
}

bool MyFirstDeclipperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDeclipperAudioProcessor::getName() const
{
    return "MyFirstDeclipper";
}

bool MyFirstDeclipperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDeclipperAudioProcessor::producesMidi() const { return false; }
bool MyFirstDeclipperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDeclipperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDeclipperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDeclipperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDeclipperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDeclipperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDeclipperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDeclipperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDeclipperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeclipperAudioProcessor();
}
