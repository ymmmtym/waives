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
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatRatio (float ratio, int)     { return juce::String (ratio, 1) + ":1"; }

    juce::String formatFrequency (float hertz, int)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (hertz, 0) + " Hz";
    }

    float parseFrequency (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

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

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // The shortest ramp the smoothers allow; the attack range starts at 0.1 ms.
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Butterworth response for the low band, so the complementary high band is
    // as flat as the split allows.
    constexpr double splitQ = 0.7071067811865476;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeEsserAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (2000.0f, 16000.0f, 6000.0f), 6000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatFrequency)
            .withValueFromStringFunction (parseFrequency)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -24.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 50.0f, 3.0f), 3.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 500.0f, 80.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, -12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::listen, versionHint }, "Listen", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDeEsserAudioProcessor::MyFirstDeEsserAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    rangeParameter     = apvts.getRawParameterValue (ParamIDs::range);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    listenParameter    = apvts.getRawParameterValue (ParamIDs::listen);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDeEsserAudioProcessor::~MyFirstDeEsserAudioProcessor() = default;

//==============================================================================
void MyFirstDeEsserAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto& filter : lowPassFilters)
        filter.reset();

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedListen.reset (sampleRate, rampSeconds);

    // A session saved bypassed (or with Listen on) starts in that state, so the
    // first block does not ramp towards it from the other side.
    const auto bypassed = bypassParameter->load() > 0.5f;

    smoothedWet.setCurrentAndTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedListen.setCurrentAndTargetValue (bypassed ? 0.0f : (listenParameter->load() > 0.5f ? 1.0f : 0.0f));

    envelopeGain = 1.0f;
    samplesUntilRetune = 0;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstDeEsserAudioProcessor::releaseResources()
{
}

bool MyFirstDeEsserAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDeEsserAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDeEsserAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDeEsserAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio       = juce::jmax (1.0f, ratioParameter->load());
    const auto rangeDb     = juce::jmin (0.0f, rangeParameter->load());
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto frequency   = frequencyParameter->load();

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedListen.setTargetValue (bypassed || listenParameter->load() <= 0.5f ? 0.0f : 1.0f);

    // One-pole coefficients for the detector's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto slope = 1.0f - 1.0f / ratio;

    auto splitCoefficients = waives::dsp::lowPass (sampleRate, frequency, splitQ);

    for (auto& filter : lowPassFilters)
        filter.setCoefficients (splitCoefficients);

    samplesUntilRetune = retuneInterval;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Thinned retune: a moving Frequency knob steps every 32 samples rather
        // than rebuilding the coefficients per sample.
        if (--samplesUntilRetune <= 0)
        {
            splitCoefficients = waives::dsp::lowPass (sampleRate, frequency, splitQ);

            for (auto& filter : lowPassFilters)
                filter.setCoefficients (splitCoefficients);

            samplesUntilRetune = retuneInterval;
        }

        float highBand[maxChannels] = { 0.0f, 0.0f };
        float detector = 0.0f;

        // The split is complementary (low + high = input), so only the low band
        // is filtered and the high band is the remainder. That keeps the sum
        // sample-exact and needs no latency compensation.
        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto low = lowPassFilters[(size_t) channel].processSample (input);
            const auto high = input - low;

            highBand[channel] = high;
            detector = juce::jmax (detector, std::abs (high));
        }

        // Stereo-linked detector: the louder side drives both channels.
        const auto levelDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb);
        const auto over = levelDb - thresholdDb;

        auto reductionDb = over > 0.0f ? -slope * over : 0.0f;
        reductionDb = juce::jmax (reductionDb, rangeDb);

        const auto targetGain = juce::Decibels::decibelsToGain (reductionDb);
        const auto coefficient = targetGain < envelopeGain ? attackCoefficient : releaseCoefficient;
        envelopeGain = coefficient * envelopeGain + (1.0f - coefficient) * targetGain;

        const auto wet = smoothedWet.getNextValue();
        const auto listen = smoothedListen.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto high = highBand[channel];
            const auto low = input - high;
            const auto processedHigh = high * envelopeGain;

            const auto dryWet = (low + processedHigh) * wet + input * (1.0f - wet);
            const auto output = listen * processedHigh + (1.0f - listen) * dryWet;

            buffer.setSample (channel, sample, output);
        }

        peakReductionDb = juce::jmax (peakReductionDb,
                                      -juce::Decibels::gainToDecibels (envelopeGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstDeEsserAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeEsserAudioProcessor::createEditor()
{
    return new MyFirstDeEsserAudioProcessorEditor (*this);
}

bool MyFirstDeEsserAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDeEsserAudioProcessor::getName() const
{
    return "MyFirstDeEsser";
}

bool MyFirstDeEsserAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDeEsserAudioProcessor::producesMidi() const { return false; }
bool MyFirstDeEsserAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDeEsserAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDeEsserAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDeEsserAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDeEsserAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDeEsserAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDeEsserAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDeEsserAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDeEsserAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeEsserAudioProcessor();
}
