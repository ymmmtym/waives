#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatSemitones (float semitones, int)
    {
        const auto sign = semitones > 0.0f ? "+" : "";
        return juce::String (sign) + juce::String (semitones, 2) + " st";
    }

    float parseSemitones (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    // A 50 ms window is long enough to hide the ramp from most material and
    // short enough that the two taps stay correlated (fewer doubling artefacts).
    constexpr double windowMs = 50.0;
    constexpr double minimumDelayMs = 5.0;

    double windowLengthSamples (double sampleRate) noexcept
    {
        return juce::jmax (16.0, windowMs * 0.001 * sampleRate);
    }

    float pitchRatio (float semitones) noexcept
    {
        return (float) std::exp2 ((double) semitones / 12.0);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPitchShifterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::pitch, versionHint }, "Pitch",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")
            .withStringFromValueFunction (formatSemitones)
            .withValueFromStringFunction (parseSemitones)));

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

MyFirstPitchShifterAudioProcessor::MyFirstPitchShifterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    pitchParameter  = apvts.getRawParameterValue (ParamIDs::pitch);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPitchShifterAudioProcessor::~MyFirstPitchShifterAudioProcessor() = default;

//==============================================================================
void MyFirstPitchShifterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil ((minimumDelayMs + windowMs + 1.0) * 0.001
                                           * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedRatio.reset (sampleRate, rampSeconds);
    smoothedEngagement.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedRatio.setCurrentAndTargetValue (pitchRatio (pitchParameter->load()));
    smoothedEngagement.setCurrentAndTargetValue (std::abs (pitchParameter->load()) < 1.0e-4f
                                                     ? 0.0f
                                                     : 1.0f);

    windowPhase = 0.0;
}

void MyFirstPitchShifterAudioProcessor::releaseResources()
{
}

bool MyFirstPitchShifterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstPitchShifterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPitchShifterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstPitchShifterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;
    const auto pitch     = pitchParameter->load();

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedRatio.setTargetValue (pitchRatio (pitch));
    smoothedEngagement.setTargetValue (std::abs (pitch) < 1.0e-4f ? 0.0f : 1.0f);

    const auto spanSamples = windowLengthSamples (sampleRate);
    const auto minimumDelaySamples = minimumDelayMs * 0.001 * sampleRate;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto ratio = smoothedRatio.getNextValue();
        const auto engagement = smoothedEngagement.getNextValue();

        // Two taps half a window apart with trapezoidal weights that sum to
        // one. Each tap is silent exactly where its own delay wraps, and the
        // flat middle keeps one tap dominant: a sin^2 pair would instead mix
        // two antiphase copies at the octave and cancel the fundamental.
        const auto phaseA = windowPhase;
        const auto phaseB = phaseA < 0.5 ? phaseA + 0.5 : phaseA - 0.5;

        const auto delayA = (float) (minimumDelaySamples + phaseA * spanSamples);
        const auto delayB = (float) (minimumDelaySamples + phaseB * spanSamples);

        const auto gainA = (float) (phaseA < 0.25 ? phaseA / 0.25
                                : phaseA < 0.75 ? 1.0
                                                : (1.0 - phaseA) / 0.25);
        const auto gainB = 1.0f - gainA;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            const auto shifted = gainA * delayLine.read (channel, delayA)
                                 + gainB * delayLine.read (channel, delayB);

            delayLine.write (channel, dry);

            const auto pitchShifted = dry + engagement * (shifted - dry);

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample, dry + wet * (pitchShifted * outputGain - dry));
        }

        delayLine.advance();

        // Ratio > 1 walks the tap towards the write head (higher pitch);
        // ratio < 1 walks it away.
        windowPhase += (1.0 - (double) ratio) / spanSamples;

        if (windowPhase >= 1.0)
            windowPhase -= 1.0;
        else if (windowPhase < 0.0)
            windowPhase += 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPitchShifterAudioProcessor::createEditor()
{
    return new MyFirstPitchShifterAudioProcessorEditor (*this);
}

bool MyFirstPitchShifterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPitchShifterAudioProcessor::getName() const
{
    return "MyFirstPitchShifter";
}

bool MyFirstPitchShifterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstPitchShifterAudioProcessor::producesMidi() const { return false; }
bool MyFirstPitchShifterAudioProcessor::isMidiEffect() const { return false; }

// No feedback path: the longest a sample can be held is one window plus the
// base delay.
double MyFirstPitchShifterAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstPitchShifterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstPitchShifterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstPitchShifterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstPitchShifterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstPitchShifterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPitchShifterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstPitchShifterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPitchShifterAudioProcessor();
}
