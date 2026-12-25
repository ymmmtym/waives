#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (std::round (hertz), 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    juce::String formatStages (float value, int)
    {
        const auto count = (int) std::lround (value);

        return count == 1 ? juce::String ("1 stage") : juce::String (count) + " stages";
    }

    juce::String formatPercent (float value, int) { return juce::String (std::round (value), 0) + " %"; }

    juce::String formatOctaves (float value, int)
    {
        const auto rounded = std::round (value * 10.0f) / 10.0f;

        return juce::String (rounded, 1) + " oct";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDispersionAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        juce::NormalisableRange<float> { 80.0f, 8000.0f, 0.0f, 0.3f }, 800.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 4.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("oct")
            .withStringFromValueFunction (formatOctaves)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::stages, versionHint }, "Stages",
        juce::NormalisableRange<float> { 0.0f, (float) maxStages, 1.0f }, 6.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatStages)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          {
                                              return (float) juce::jlimit (0, maxStages,
                                                                           text.getIntValue());
                                          })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDispersionAudioProcessor::MyFirstDispersionAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    spreadParameter    = apvts.getRawParameterValue (ParamIDs::spread);
    stagesParameter    = apvts.getRawParameterValue (ParamIDs::stages);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDispersionAudioProcessor::~MyFirstDispersionAudioProcessor() = default;

//==============================================================================
void MyFirstDispersionAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedFrequency.reset (sampleRate, rampSeconds);
    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutput.reset (sampleRate, rampSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    // A session saved with bypass engaged starts dry, so the first block does
    // not smear the signal on its way down.
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutput.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    resetStages();
    updateCoefficients (frequencyParameter->load());
}

void MyFirstDispersionAudioProcessor::releaseResources()
{
}

bool MyFirstDispersionAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstDispersionAudioProcessor::resetStages()
{
    for (auto& channel : stageStates)
        for (auto& stage : channel)
            stage = StageState {};
}

void MyFirstDispersionAudioProcessor::updateCoefficients (float hertz)
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto spreadOctaves = juce::jlimit (0.0f, 4.0f, spreadParameter->load());
    // tan() blows up at Nyquist; keeping the cutoffs well below it also keeps
    // every |a| < 1, which is what makes the cascade stable.
    const auto highestCutoff = (float) (sampleRate * 0.45);

    for (int index = 0; index < maxStages; ++index)
    {
        // -0.5 .. +0.5 across the cascade, so the stages straddle FREQUENCY.
        const auto position = (float) index / (float) (maxStages - 1) - 0.5f;
        const auto cutoff   = juce::jlimit (20.0f, highestCutoff,
                                            hertz * std::exp2 (position * spreadOctaves));
        const auto k        = std::tan (juce::MathConstants<float>::pi * cutoff / (float) sampleRate);

        coefficients[(size_t) index] = (k - 1.0f) / (k + 1.0f);
    }
}

//==============================================================================
void MyFirstDispersionAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDispersionAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDispersionAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples == 0 || numChannels == 0)
        return;

    const auto stageCount = juce::jlimit (0, maxStages, (int) std::lround (stagesParameter->load()));
    const auto bypassed   = forceBypass || bypassParameter->load() > 0.5f;
    const auto mixTarget  = bypassed
                                ? 0.0f
                                : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);
    // Bypass is a plain passthrough, so the trim goes with it: a bypassed
    // plugin must not change the level.
    const auto outputTarget = bypassed
                                  ? 1.0f
                                  : juce::Decibels::decibelsToGain (outputParameter->load());

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedMix.setTargetValue (mixTarget);
    smoothedOutput.setTargetValue (outputTarget);

    for (int start = 0; start < numSamples; start += controlChunk)
    {
        const auto chunk = juce::jmin (controlChunk, numSamples - start);

        updateCoefficients (smoothedFrequency.getCurrentValue());
        smoothedFrequency.skip (chunk);

        for (int i = 0; i < chunk; ++i)
        {
            const auto mix  = smoothedMix.getNextValue();
            const auto gain = smoothedOutput.getNextValue();

            for (int channel = 0; channel < numChannels; ++channel)
            {
                auto* samples = buffer.getWritePointer (channel);
                const auto dry = samples[start + i];
                auto wet = dry;

                for (int stage = 0; stage < stageCount; ++stage)
                {
                    const auto a = coefficients[(size_t) stage];
                    auto& state = stageStates[(size_t) channel][(size_t) stage];
                    const auto y = a * wet + state.x1 - a * state.y1;

                    state.x1 = wet;
                    state.y1 = y;
                    wet = y;
                }

                samples[start + i] = (dry + (wet - dry) * mix) * gain;
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDispersionAudioProcessor::createEditor()
{
    return new MyFirstDispersionAudioProcessorEditor (*this);
}

bool MyFirstDispersionAudioProcessor::hasEditor() const                      { return true; }
const juce::String MyFirstDispersionAudioProcessor::getName() const          { return "MyFirstDispersion"; }
bool MyFirstDispersionAudioProcessor::acceptsMidi() const                    { return false; }
bool MyFirstDispersionAudioProcessor::producesMidi() const                   { return false; }
bool MyFirstDispersionAudioProcessor::isMidiEffect() const                   { return false; }
double MyFirstDispersionAudioProcessor::getTailLengthSeconds() const         { return 0.0; }

int MyFirstDispersionAudioProcessor::getNumPrograms()                        { return 1; }
int MyFirstDispersionAudioProcessor::getCurrentProgram()                     { return 0; }
void MyFirstDispersionAudioProcessor::setCurrentProgram (int)                { }
const juce::String MyFirstDispersionAudioProcessor::getProgramName (int)     { return {}; }
void MyFirstDispersionAudioProcessor::changeProgramName (int, const juce::String&) { }

//==============================================================================
void MyFirstDispersionAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDispersionAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDispersionAudioProcessor();
}
