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
MyFirstTruePeakLimiterAudioProcessor::createParameterLayout()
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

MyFirstTruePeakLimiterAudioProcessor::MyFirstTruePeakLimiterAudioProcessor()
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

    // 4x (factor 2) with integer latency, so the host compensates exactly the
    // delay the signal actually gets.
    oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
}

MyFirstTruePeakLimiterAudioProcessor::~MyFirstTruePeakLimiterAudioProcessor()
{
    stopTimer();
}

//==============================================================================
void MyFirstTruePeakLimiterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto channels = juce::jmax (1, juce::jmax (getTotalNumInputChannels(),
                                                    getTotalNumOutputChannels()));

    maximumBlockSize = juce::jmax (1, samplesPerBlock);
    oversampler->initProcessing ((size_t) maximumBlockSize);
    oversampler->reset();

    maximumLookaheadSamples   = juce::jmax (1, (int) std::lround (maximumLookaheadMs * 0.001 * sampleRate));
    maximumLookaheadSamples4x = maximumLookaheadSamples * 4;

    // Two extra samples of headroom: DelayLine::read() keeps one sample of
    // interpolation room on either side of the requested delay.
    wetDelay.prepare (2, maximumLookaheadSamples4x + 8);
    wetDelay.reset();

    const auto maximumDryDelay = oversampler->getLatencyInSamples() + maximumLookaheadSamples;
    dryDelay.prepare (channels, maximumDryDelay + maximumBlockSize + 8);
    dryDelay.reset();

    dryScratch.setSize (channels, maximumBlockSize, false, true, false);
    dryScratch.clear();

    constexpr double rampSeconds = 0.02;
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    envelopeGain = 1.0f;
    holdSamples = 0;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);

    const auto lookahead = juce::jlimit (1, maximumLookaheadSamples,
                                         (int) std::lround (lookaheadParameter->load()
                                                            * 0.001 * sampleRate));
    reportedLatencySamples.store (oversampler->getLatencyInSamples() + lookahead,
                                  std::memory_order_relaxed);

    // The delay the audio thread uses follows the lookahead parameter, so the
    // host has to be told again whenever that changes.
    publishLatency();
    startTimerHz (10);
}

void MyFirstTruePeakLimiterAudioProcessor::releaseResources()
{
    stopTimer();
}

void MyFirstTruePeakLimiterAudioProcessor::publishLatency()
{
    const auto samples = reportedLatencySamples.load (std::memory_order_relaxed);

    if (samples != getLatencySamples())
        setLatencySamples (samples);
}

void MyFirstTruePeakLimiterAudioProcessor::timerCallback()
{
    publishLatency();
}

bool MyFirstTruePeakLimiterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTruePeakLimiterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTruePeakLimiterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTruePeakLimiterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0 || maximumBlockSize <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // 0.05 dB of headroom for the downsampling filter's overshoot, so the
    // reconstructed true peak also stays under the requested ceiling.
    const auto ceilingGain = juce::Decibels::decibelsToGain (ceilingParameter->load()) * 0.9943f;
    const auto releaseSec  = juce::jmax (1.0e-4f, releaseParameter->load() * 0.001f);
    const auto lookaheadSamples = juce::jlimit (1, maximumLookaheadSamples,
                                                (int) std::lround (lookaheadParameter->load()
                                                                   * 0.001 * sampleRate));
    const auto lookaheadSamples4x = lookaheadSamples * 4;
    const auto totalLatencySamples = oversampler->getLatencyInSamples() + lookaheadSamples;

    reportedLatencySamples.store (totalLatencySamples, std::memory_order_relaxed);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    // One-pole release at the oversampled rate, recalculated per block.
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate * 4.0));

    const auto wetDelaySamples = (float) lookaheadSamples4x;
    const auto dryDelaySamples = (float) totalLatencySamples;

    float peakReductionDb = 0.0f;

    for (int start = 0; start < numSamples; start += maximumBlockSize)
    {
        const auto length = juce::jmin (maximumBlockSize, numSamples - start);

        // Capture the dry path before the oversampler overwrites the block.
        for (int i = 0; i < length; ++i)
        {
            for (int channel = 0; channel < numChannels; ++channel)
            {
                dryDelay.write (channel, buffer.getSample (channel, start + i));
                dryScratch.setSample (channel, i, dryDelay.read (channel, dryDelaySamples));
            }

            dryDelay.advance();
        }

        auto block = juce::dsp::AudioBlock<float> (buffer)
                         .getSubBlock ((size_t) start, (size_t) length)
                         .getSubsetChannelBlock (0, (size_t) numChannels);

        auto upsampled = oversampler->processSamplesUp (block);
        const auto upsampledSamples = (int) upsampled.getNumSamples();

        for (int sample = 0; sample < upsampledSamples; ++sample)
        {
            // Stereo-linked detector on the oversampled signal: the gain is
            // already down when the peak reaches the output after lookahead.
            float detector = 0.0f;

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto value = upsampled.getSample (channel, sample);
                detector = std::isfinite (value) ? juce::jmax (detector, std::abs (value))
                                                 : detector;
            }

            const auto targetGain = detector > ceilingGain ? ceilingGain / detector : 1.0f;

            if (targetGain < envelopeGain)
            {
                envelopeGain = targetGain;
                holdSamples = lookaheadSamples4x + 1;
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
                wetDelay.write (channel, upsampled.getSample (channel, sample));

            // Enforce the ceiling on the sample that actually leaves the
            // limiter, so release can never lift the gain over a peak still in
            // the lookahead line.
            float delayedPeak = 0.0f;

            for (int channel = 0; channel < numChannels; ++channel)
                delayedPeak = juce::jmax (delayedPeak,
                                          std::abs (wetDelay.read (channel, wetDelaySamples)));

            const auto requiredGain = delayedPeak > ceilingGain ? ceilingGain / delayedPeak : 1.0f;
            const auto appliedGain = juce::jmin (envelopeGain, requiredGain);

            for (int channel = 0; channel < numChannels; ++channel)
                upsampled.setSample (channel, sample,
                                     wetDelay.read (channel, wetDelaySamples) * appliedGain);

            wetDelay.advance();

            peakReductionDb = juce::jmax (peakReductionDb,
                                          -juce::Decibels::gainToDecibels (appliedGain,
                                                                           silenceFloorDb));
        }

        oversampler->processSamplesDown (block);

        for (int i = 0; i < length; ++i)
        {
            const auto wet = smoothedWet.getNextValue();

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto limited = buffer.getSample (channel, start + i);
                const auto dry = dryScratch.getSample (channel, i);
                buffer.setSample (channel, start + i,
                                  wet * limited + (1.0f - wet) * dry);
            }
        }
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstTruePeakLimiterAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTruePeakLimiterAudioProcessor::createEditor()
{
    return new MyFirstTruePeakLimiterAudioProcessorEditor (*this);
}

bool MyFirstTruePeakLimiterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTruePeakLimiterAudioProcessor::getName() const
{
    return "MyFirstTruePeakLimiter";
}

bool MyFirstTruePeakLimiterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTruePeakLimiterAudioProcessor::producesMidi() const { return false; }
bool MyFirstTruePeakLimiterAudioProcessor::isMidiEffect() const { return false; }

double MyFirstTruePeakLimiterAudioProcessor::getTailLengthSeconds() const
{
    const auto releaseSeconds = releaseParameter->load() * 0.001;

    return juce::jmin (10.0, maximumLookaheadMs * 0.001 + 5.0 * releaseSeconds);
}

//==============================================================================
int MyFirstTruePeakLimiterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTruePeakLimiterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTruePeakLimiterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTruePeakLimiterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTruePeakLimiterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTruePeakLimiterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTruePeakLimiterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTruePeakLimiterAudioProcessor();
}
