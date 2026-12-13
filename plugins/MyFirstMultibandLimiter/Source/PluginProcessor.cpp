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

    juce::String formatHertz (float hertz, int)
    {
        // Pick the unit after rounding so "999.6 Hz" never prints as
        // "1000 Hz", which would parse back and print as "1.00 kHz".
        const auto rounded = std::round (hertz);

        return rounded >= 1000.0f ? juce::String (rounded / 1000.0f, 2) + " kHz"
                                  : juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding so "999.99 ms" never prints as
        // "1000.0 ms", which would parse back as one second.
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        return rounded >= 1000.0f ? juce::String (rounded / 1000.0f, 2) + " s"
                                  : juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        return trimmed.containsIgnoreCase ("ms") ? numeric
                                                 : (trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f
                                                                                     : numeric);
    }

    // Butterworth Q for one section of a Linkwitz-Riley pair.
    constexpr double butterworthQ = 0.7071067811865476;

    constexpr float silenceFloorDb = -120.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandLimiterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low / Mid Crossover",
        makeLogRange (40.0f, 500.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "Mid / High Crossover",
        makeLogRange (800.0f, 12000.0f, 4000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ceiling, versionHint }, "Ceiling",
        juce::NormalisableRange<float> { -12.0f, 0.0f, 0.1f }, -1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandLimiterAudioProcessor::MyFirstMultibandLimiterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    ceilingParameter       = apvts.getRawParameterValue (ParamIDs::ceiling);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandLimiterAudioProcessor::~MyFirstMultibandLimiterAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandLimiterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto channels = juce::jlimit (1, maxChannels,
                                        juce::jmax (getTotalNumInputChannels(),
                                                    getTotalNumOutputChannels()));

    latencySamples = juce::jmax (1, (int) std::lround (lookaheadMs * 0.001 * sampleRate));

    // Two extra samples of headroom: DelayLine::read() keeps one sample of
    // interpolation room on either side of the requested delay.
    limiterDelay.prepare (channels, latencySamples + 4);
    limiterDelay.reset();
    dryDelay.prepare (channels, latencySamples + 4);
    dryDelay.reset();

    updateCrossoverCoefficients (sampleRate);

    for (auto& stage : filters)
        for (auto& channel : stage)
            channel.reset();

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    bandGain = { 1.0f, 1.0f, 1.0f };
    limiterGain = 1.0f;
    holdSamples = 0;

    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
    reportedLatencySamples.store (latencySamples, std::memory_order_relaxed);
    setLatencySamples (latencySamples);
}

void MyFirstMultibandLimiterAudioProcessor::releaseResources() {}

void MyFirstMultibandLimiterAudioProcessor::updateCrossoverCoefficients (double sampleRate)
{
    const auto lowFrequency  = (double) lowCrossoverParameter->load();
    const auto highFrequency = (double) highCrossoverParameter->load();

    const auto lowLowPass = waives::dsp::lowPass (sampleRate, lowFrequency, butterworthQ);
    const auto midLowPass = waives::dsp::lowPass (sampleRate, highFrequency, butterworthQ);

    for (int channel = 0; channel < maxChannels; ++channel)
    {
        filters[0][(size_t) channel].setCoefficients (lowLowPass);
        filters[2][(size_t) channel].setCoefficients (midLowPass);
    }
}

bool MyFirstMultibandLimiterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandLimiterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandLimiterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandLimiterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (maxChannels, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    updateCrossoverCoefficients (sampleRate);

    const auto ceilingGain = juce::Decibels::decibelsToGain (ceilingParameter->load());
    const auto outputGain  = juce::Decibels::decibelsToGain (outputParameter->load());
    const auto releaseSec  = juce::jmax (1.0e-4f, releaseParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    // One-pole release, recalculated per block rather than per sample.
    const auto releaseCoefficient = (float) std::exp (-1.0 / ((double) releaseSec * sampleRate));

    const auto delay = (float) latencySamples;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // ---- Linkwitz-Riley split: low / mid / high -------------------------
        float band[3][maxChannels] {};

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto input = buffer.getSample (channel, sample);

            // Subtractive split: the high part is what the low-pass leaves
            // behind, so the three bands always sum back to the input exactly.
            const auto low = filters[0][index].processSample (input);
            const auto rest = input - low;
            const auto mid = filters[2][index].processSample (rest);
            const auto high = rest - mid;

            band[0][channel] = low;
            band[1][channel] = mid;
            band[2][channel] = high;
        }

        // ---- One linked gain per band --------------------------------------
        for (int bandIndex = 0; bandIndex < 3; ++bandIndex)
        {
            float detector = 0.0f;

            for (int channel = 0; channel < numChannels; ++channel)
                detector = juce::jmax (detector, std::abs (band[bandIndex][channel]));

            const auto targetGain = detector > ceilingGain ? ceilingGain / detector : 1.0f;

            // Instant attack keeps the band from overshooting; the release
            // only ever raises the gain, so it cannot let a peak through.
            auto& gain = bandGain[(size_t) bandIndex];

            gain = targetGain < gain
                       ? targetGain
                       : juce::jmin (targetGain,
                                     releaseCoefficient * gain
                                         + (1.0f - releaseCoefficient) * targetGain);

            if (targetGain < 0.9999f)
                peakReductionDb = juce::jmax (peakReductionDb,
                                              -juce::Decibels::gainToDecibels (targetGain, silenceFloorDb));
        }

        // ---- Sum the limited bands, then catch what is left ----------------
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            float value = 0.0f;

            for (int bandIndex = 0; bandIndex < 3; ++bandIndex)
                value += band[bandIndex][channel] * bandGain[(size_t) bandIndex];

            detector = juce::jmax (detector, std::abs (value));

            limiterDelay.write (channel, value);
            dryDelay.write (channel, buffer.getSample (channel, sample));
        }

        const auto targetGain = detector > ceilingGain ? ceilingGain / detector : 1.0f;

        // Instant attack, then hold the minimum for the whole lookahead window:
        // a peak that enters the delay line has to stay limited until it leaves.
        if (targetGain < limiterGain)
        {
            limiterGain = targetGain;
            holdSamples = latencySamples + 1;
        }
        else if (holdSamples > 0)
        {
            limiterGain = juce::jmin (limiterGain, targetGain);
            --holdSamples;
        }
        else
        {
            limiterGain = juce::jmin (targetGain,
                                      releaseCoefficient * limiterGain
                                          + (1.0f - releaseCoefficient) * targetGain);
        }

        // The ceiling is enforced on the sample that actually leaves the
        // limiter, so the release can never lift the gain over a peak that is
        // still in the delay line.
        float delayedPeak = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            delayedPeak = juce::jmax (delayedPeak, std::abs (limiterDelay.read (channel, delay)));

        const auto requiredGain = delayedPeak > ceilingGain ? ceilingGain / delayedPeak : 1.0f;
        const auto appliedGain = juce::jmin (limiterGain, requiredGain);

        const auto wet = smoothedMix.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto limited = limiterDelay.read (channel, delay) * appliedGain * outputGain;
            const auto dry = dryDelay.read (channel, delay);

            // Both sides of the mix come from the same delay, so bypassing never
            // shifts the track against the rest of the session.
            buffer.setSample (channel, sample, wet * limited + (1.0f - wet) * dry);
        }

        limiterDelay.advance();
        dryDelay.advance();

        // A bypassed or fully dry mix is not being limited, so it must not move
        // the meter.
        if (wet > 0.0f)
            peakReductionDb = juce::jmax (peakReductionDb,
                                          -juce::Decibels::gainToDecibels (appliedGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstMultibandLimiterAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandLimiterAudioProcessor::createEditor()
{
    return new MyFirstMultibandLimiterAudioProcessorEditor (*this);
}

bool MyFirstMultibandLimiterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandLimiterAudioProcessor::getName() const
{
    return "MyFirstMultibandLimiter";
}

bool MyFirstMultibandLimiterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandLimiterAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandLimiterAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMultibandLimiterAudioProcessor::getTailLengthSeconds() const
{
    const auto releaseSeconds = releaseParameter->load() * 0.001;

    return juce::jmin (10.0, lookaheadMs * 0.001 + 5.0 * releaseSeconds);
}

//==============================================================================
int MyFirstMultibandLimiterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandLimiterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandLimiterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandLimiterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandLimiterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandLimiterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandLimiterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandLimiterAudioProcessor();
}
