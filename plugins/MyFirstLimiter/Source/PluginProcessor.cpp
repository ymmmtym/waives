#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // A range whose 0..1 midpoint lands on `centre`, i.e. a log-style control.
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding, not before: 999.99 ms would print as
        // "1000.0 ms", which parses back as 1000 ms and prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // The delay line is sized for this window, so the lookahead parameter can be
    // automated without ever allocating on the audio thread.
    constexpr double maximumLookaheadMs = 20.0;

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLimiterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ceiling, versionHint }, "Ceiling",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -1.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lookahead, versionHint }, "Lookahead",
        juce::NormalisableRange<float> { 1.0f, (float) maximumLookaheadMs, 0.1f }, 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 100.0f), 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstLimiterAudioProcessor::MyFirstLimiterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    ceilingParameter   = apvts.getRawParameterValue (ParamIDs::ceiling);
    lookaheadParameter = apvts.getRawParameterValue (ParamIDs::lookahead);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLimiterAudioProcessor::~MyFirstLimiterAudioProcessor()
{
    stopTimer();
}

//==============================================================================
void MyFirstLimiterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto channels = juce::jmax (1, juce::jmax (getTotalNumInputChannels(),
                                                    getTotalNumOutputChannels()));

    maximumLookaheadSamples = juce::jmax (1, (int) std::lround (maximumLookaheadMs * 0.001 * sampleRate));

    // Two extra samples of headroom: DelayLine::read() keeps one sample of
    // interpolation room on either side of the requested delay.
    delayLine.prepare (channels, maximumLookaheadSamples + 4);
    delayLine.reset();

    constexpr double rampSeconds = 0.02;
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    envelopeGain = 1.0f;
    holdSamples = 0;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);

    reportedLatencySamples.store (juce::jlimit (1, maximumLookaheadSamples,
                                                (int) std::lround (lookaheadParameter->load()
                                                                   * 0.001 * sampleRate)),
                                  std::memory_order_relaxed);

    // The delay the audio thread uses follows the lookahead parameter, so the
    // host has to be told again whenever that changes.
    publishLatency();
    startTimerHz (10);
}

void MyFirstLimiterAudioProcessor::releaseResources()
{
    stopTimer();
}

void MyFirstLimiterAudioProcessor::publishLatency()
{
    const auto samples = reportedLatencySamples.load (std::memory_order_relaxed);

    if (samples != getLatencySamples())
        setLatencySamples (samples);
}

void MyFirstLimiterAudioProcessor::timerCallback()
{
    publishLatency();
}

bool MyFirstLimiterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLimiterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLimiterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLimiterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto ceilingGain = juce::Decibels::decibelsToGain (ceilingParameter->load());
    const auto releaseSec  = juce::jmax (1.0e-4f, releaseParameter->load() * 0.001f);
    const auto lookaheadSamples = juce::jlimit (1, maximumLookaheadSamples,
                                                (int) std::lround (lookaheadParameter->load()
                                                                   * 0.001 * sampleRate));

    reportedLatencySamples.store (lookaheadSamples, std::memory_order_relaxed);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    // One-pole release, recalculated per block rather than per sample.
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    const auto delay = (float) lookaheadSamples;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector on the undelayed input, so the gain is already
        // down when that sample reaches the output `lookaheadSamples` later.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto value = buffer.getSample (channel, sample);
            detector = std::isfinite (value) ? juce::jmax (detector, std::abs (value)) : detector;
        }

        const auto targetGain = detector > ceilingGain ? ceilingGain / detector : 1.0f;

        // Instant attack, then hold the minimum for the whole lookahead window:
        // a peak that enters the delay line has to stay limited until it leaves
        // it. The release only starts once that window has passed.
        if (targetGain < envelopeGain)
        {
            envelopeGain = targetGain;
            holdSamples = lookaheadSamples + 1;
        }
        else if (holdSamples > 0)
        {
            envelopeGain = juce::jmin (envelopeGain, targetGain);
            --holdSamples;
        }
        else
        {
            envelopeGain = juce::jmin (targetGain,
                                       releaseCoefficient * envelopeGain
                                           + (1.0f - releaseCoefficient) * targetGain);
        }

        for (int channel = 0; channel < numChannels; ++channel)
            delayLine.write (channel, buffer.getSample (channel, sample));

        // The ceiling is enforced on the sample that actually leaves the
        // limiter, so the release can never lift the gain over a peak that is
        // still in the delay line.
        float delayedPeak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            delayedPeak = juce::jmax (delayedPeak, std::abs (delayLine.read (channel, delay)));

        const auto requiredGain = delayedPeak > ceilingGain ? ceilingGain / delayedPeak : 1.0f;
        const auto appliedGain = juce::jmin (envelopeGain, requiredGain);

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto delayed = delayLine.read (channel, delay);

            // Both sides of the mix come from the same delay line, so bypassing
            // never shifts the track against the rest of the session.
            buffer.setSample (channel, sample,
                              wet * delayed * appliedGain + (1.0f - wet) * delayed);
        }

        delayLine.advance();

        // A bypassed or fully dry mix is not being limited, so it must not move
        // the meter.
        if (wet > 0.0f)
            peakReductionDb = juce::jmax (peakReductionDb,
                                          -juce::Decibels::gainToDecibels (appliedGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstLimiterAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLimiterAudioProcessor::createEditor()
{
    return new MyFirstLimiterAudioProcessorEditor (*this);
}

bool MyFirstLimiterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLimiterAudioProcessor::getName() const
{
    return "MyFirstLimiter";
}

bool MyFirstLimiterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLimiterAudioProcessor::producesMidi() const { return false; }
bool MyFirstLimiterAudioProcessor::isMidiEffect() const { return false; }

double MyFirstLimiterAudioProcessor::getTailLengthSeconds() const
{
    const auto releaseSeconds = releaseParameter->load() * 0.001;

    return juce::jmin (10.0, maximumLookaheadMs * 0.001 + 5.0 * releaseSeconds);
}

//==============================================================================
int MyFirstLimiterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLimiterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLimiterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLimiterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLimiterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLimiterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLimiterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLimiterAudioProcessor();
}
