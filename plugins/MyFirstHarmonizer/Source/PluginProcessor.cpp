#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatSemitones (float semitones, int)
    {
        const auto rounded = std::round (semitones);
        const auto sign = rounded > 0.0f ? "+" : "";
        return juce::String (sign) + juce::String ((int) rounded) + " st";
    }

    float parseSemitones (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    // A 50 ms window hides the ramp from most material while keeping the two
    // taps correlated, which limits the doubling artefacts.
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

    // Trapezoidal tap weight: silent at the window edge, flat in the middle.
    // A sin^2 pair would put the two taps in antiphase at the octave and cancel
    // the fundamental.
    float tapWeight (double phase) noexcept
    {
        if (phase < 0.25)
            return (float) (phase / 0.25);

        if (phase < 0.75)
            return 1.0f;

        return (float) ((1.0 - phase) / 0.25);
    }

    // Two taps half a window apart, weighted so the pair sums to one.
    float readShifted (const waives::dsp::DelayLine& line, int channel,
                       double phase, double minimumDelaySamples, double spanSamples) noexcept
    {
        const auto phaseB = phase < 0.5 ? phase + 0.5 : phase - 0.5;

        const auto delayA = (float) (minimumDelaySamples + phase * spanSamples);
        const auto delayB = (float) (minimumDelaySamples + phaseB * spanSamples);

        const auto gainA = tapWeight (phase);

        return gainA * line.read (channel, delayA)
               + (1.0f - gainA) * line.read (channel, delayB);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstHarmonizerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto intervalRange = juce::NormalisableRange<float> { -12.0f, 12.0f, 1.0f };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::interval1, versionHint }, "Voice 1 Interval",
        intervalRange, 4.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")
            .withStringFromValueFunction (formatSemitones)
            .withValueFromStringFunction (parseSemitones)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level1, versionHint }, "Voice 1 Level",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::interval2, versionHint }, "Voice 2 Interval",
        intervalRange, 7.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")
            .withStringFromValueFunction (formatSemitones)
            .withValueFromStringFunction (parseSemitones)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level2, versionHint }, "Voice 2 Level",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::dry, versionHint }, "Dry",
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

MyFirstHarmonizerAudioProcessor::MyFirstHarmonizerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    interval1Parameter = apvts.getRawParameterValue (ParamIDs::interval1);
    level1Parameter    = apvts.getRawParameterValue (ParamIDs::level1);
    interval2Parameter = apvts.getRawParameterValue (ParamIDs::interval2);
    level2Parameter    = apvts.getRawParameterValue (ParamIDs::level2);
    dryParameter       = apvts.getRawParameterValue (ParamIDs::dry);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstHarmonizerAudioProcessor::~MyFirstHarmonizerAudioProcessor() = default;

//==============================================================================
void MyFirstHarmonizerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil ((minimumDelayMs + windowMs + 1.0) * 0.001
                                           * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedDryLevel.reset (sampleRate, rampSeconds);
    smoothedLevel1.reset (sampleRate, rampSeconds);
    smoothedLevel2.reset (sampleRate, rampSeconds);
    smoothedRatio1.reset (sampleRate, rampSeconds);
    smoothedRatio2.reset (sampleRate, rampSeconds);
    smoothedEngagement1.reset (sampleRate, rampSeconds);
    smoothedEngagement2.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a fully wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    smoothedDryLevel.setCurrentAndTargetValue (dryParameter->load() * 0.01f);
    smoothedLevel1.setCurrentAndTargetValue (level1Parameter->load() * 0.01f);
    smoothedLevel2.setCurrentAndTargetValue (level2Parameter->load() * 0.01f);

    const auto interval1 = interval1Parameter->load();
    const auto interval2 = interval2Parameter->load();

    smoothedRatio1.setCurrentAndTargetValue (pitchRatio (interval1));
    smoothedRatio2.setCurrentAndTargetValue (pitchRatio (interval2));
    smoothedEngagement1.setCurrentAndTargetValue (std::abs (interval1) < 0.01f ? 0.0f : 1.0f);
    smoothedEngagement2.setCurrentAndTargetValue (std::abs (interval2) < 0.01f ? 0.0f : 1.0f);

    windowPhase1 = 0.0;
    windowPhase2 = 0.0;
}

void MyFirstHarmonizerAudioProcessor::releaseResources()
{
}

bool MyFirstHarmonizerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstHarmonizerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstHarmonizerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstHarmonizerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    const auto wetTarget = bypassed ? 0.0f : 1.0f;

    const auto interval1 = interval1Parameter->load();
    const auto interval2 = interval2Parameter->load();

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedDryLevel.setTargetValue (dryParameter->load() * 0.01f);
    smoothedLevel1.setTargetValue (level1Parameter->load() * 0.01f);
    smoothedLevel2.setTargetValue (level2Parameter->load() * 0.01f);
    smoothedRatio1.setTargetValue (pitchRatio (interval1));
    smoothedRatio2.setTargetValue (pitchRatio (interval2));
    smoothedEngagement1.setTargetValue (std::abs (interval1) < 0.01f ? 0.0f : 1.0f);
    smoothedEngagement2.setTargetValue (std::abs (interval2) < 0.01f ? 0.0f : 1.0f);

    const auto spanSamples = windowLengthSamples (sampleRate);
    const auto minimumDelaySamples = minimumDelayMs * 0.001 * sampleRate;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet        = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto dryLevel   = smoothedDryLevel.getNextValue();
        const auto level1     = smoothedLevel1.getNextValue();
        const auto level2     = smoothedLevel2.getNextValue();
        const auto ratio1     = smoothedRatio1.getNextValue();
        const auto ratio2     = smoothedRatio2.getNextValue();
        const auto engage1    = smoothedEngagement1.getNextValue();
        const auto engage2    = smoothedEngagement2.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            const auto shifted1 = readShifted (delayLine, channel, windowPhase1,
                                               minimumDelaySamples, spanSamples);
            const auto shifted2 = readShifted (delayLine, channel, windowPhase2,
                                               minimumDelaySamples, spanSamples);

            delayLine.write (channel, dry);

            // At unison the granular taps are a fixed comb, so the voice falls
            // back to a clean copy of the input.
            const auto voice1 = dry + engage1 * (shifted1 - dry);
            const auto voice2 = dry + engage2 * (shifted2 - dry);

            const auto processed = dry * dryLevel
                                   + outputGain * (voice1 * level1 + voice2 * level2);

            // Output trims the harmony only; a settled bypass has to return
            // the input unchanged whatever Output says.
            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }

        delayLine.advance();

        windowPhase1 += (1.0 - (double) ratio1) / spanSamples;
        windowPhase2 += (1.0 - (double) ratio2) / spanSamples;

        if (windowPhase1 >= 1.0)
            windowPhase1 -= 1.0;
        else if (windowPhase1 < 0.0)
            windowPhase1 += 1.0;

        if (windowPhase2 >= 1.0)
            windowPhase2 -= 1.0;
        else if (windowPhase2 < 0.0)
            windowPhase2 += 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstHarmonizerAudioProcessor::createEditor()
{
    return new MyFirstHarmonizerAudioProcessorEditor (*this);
}

bool MyFirstHarmonizerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstHarmonizerAudioProcessor::getName() const
{
    return "MyFirstHarmonizer";
}

bool MyFirstHarmonizerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstHarmonizerAudioProcessor::producesMidi() const { return false; }
bool MyFirstHarmonizerAudioProcessor::isMidiEffect() const { return false; }

// No feedback path: the longest a sample can be held is one window plus the
// base delay.
double MyFirstHarmonizerAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstHarmonizerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstHarmonizerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstHarmonizerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstHarmonizerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstHarmonizerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstHarmonizerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstHarmonizerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstHarmonizerAudioProcessor();
}
