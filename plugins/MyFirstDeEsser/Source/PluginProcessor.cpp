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

    juce::String formatDecibels (float db, int)     { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    juce::String formatFrequency (float hertz, int)
    {
        const auto rounded = std::round (hertz * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 1) + " Hz";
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

    constexpr float silenceFloorDb = -120.0f;
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Same crossover on both sides of the split so the bands recombine without
    // a dip; Q = 1/sqrt(2) is the Butterworth value.
    constexpr double splitQ = 0.7071067811865476;

    // Rebuilding coefficients touches sin()/cos(); doing it every 32 samples
    // keeps a knob move smooth without paying for it per sample.
    constexpr int coefficientInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeEsserAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (2000.0f, 12000.0f, 6500.0f), 6500.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatFrequency)
            .withValueFromStringFunction (parseFrequency)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -24.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 30.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 50.0f, 2.0f), 2.0f,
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
    rangeParameter     = apvts.getRawParameterValue (ParamIDs::range);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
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
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedSplitFrequency.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedSplitFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& filter : lowBand)
        filter.reset();

    for (auto& filter : highBand)
        filter.reset();

    envelopeGain = 1.0f;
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
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto rangeDb     = juce::jmax (0.0f, rangeParameter->load());
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto listen      = listenParameter->load() > 0.5f;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedSplitFrequency.setTargetValue (frequencyParameter->load());
    smoothedWet.setTargetValue (wetTarget);

    // One-pole coefficients for the detector's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    auto coefficientCountdown = 0;

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto splitNow = smoothedSplitFrequency.getNextValue();

        if (coefficientCountdown-- <= 0)
        {
            coefficientCountdown = coefficientInterval;

            const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, splitNow, splitQ);
            const auto highCoefficients = waives::dsp::highPass (sampleRate, splitNow, splitQ);

            for (size_t channel = 0; channel < lowBand.size(); ++channel)
            {
                lowBand[channel].setCoefficients (lowCoefficients);
                highBand[channel].setCoefficients (highCoefficients);
            }
        }

        // Sibilance detector: the loudest high band across channels, so both
        // sides duck together and the image stays put.
        float detector = 0.0f;
        float low[2] = { 0.0f, 0.0f };
        float high[2] = { 0.0f, 0.0f };

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto stateIndex = (size_t) juce::jmin (channel, (int) lowBand.size() - 1);
            const auto x = buffer.getSample (channel, sample);

            low[stateIndex]  = lowBand[stateIndex].processSample (x);
            high[stateIndex] = highBand[stateIndex].processSample (x);

            detector = juce::jmax (detector, std::abs (high[stateIndex]));
        }

        const auto levelDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb);
        const auto over = levelDb - thresholdDb;

        // Range caps how far the high band is pulled down; above the threshold
        // the band is held at it until the cap is reached, which is what makes
        // a de-esser transparent on everything but the sibilant.
        const auto reductionDb = -juce::jmin (rangeDb, juce::jmax (0.0f, over));

        const auto targetGain = juce::Decibels::decibelsToGain (reductionDb);
        const auto coefficient = targetGain < envelopeGain ? attackCoefficient : releaseCoefficient;
        envelopeGain = coefficient * envelopeGain + (1.0f - coefficient) * targetGain;

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto stateIndex = (size_t) juce::jmin (channel, (int) lowBand.size() - 1);
            const auto x = buffer.getSample (channel, sample);

            const auto compressed = low[stateIndex] + high[stateIndex] * envelopeGain;

            // Listen swaps the output for the band the detector works on, so
            // frequency and threshold can be set against the sibilant itself.
            const auto effected = listen ? high[stateIndex] : compressed;
            const auto mixed = x + (effected - x) * wet;

            buffer.setSample (channel, sample, mixed);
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
