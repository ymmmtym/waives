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
    juce::String formatSignedPercent (float percent, int)
    {
        return (percent > 0.0f ? "+" : "") + juce::String (percent, 1) + " %";
    }

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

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

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        return trimmed.containsIgnoreCase ("ms") ? numeric : numeric * 1000.0f;
    }

    // Keeps the ratio finite at silence without letting it reach 1/0.
    constexpr float envelopeFloor = 1.0e-6f;

    // +/- 24 dB is as far as a shaper should ever go; beyond that a transient
    // would just be clipped by the host anyway.
    constexpr float minimumGain = 1.0f / 16.0f;
    constexpr float maximumGain = 16.0f;

    // 1/sqrt(2): two cascaded Butterworth sections make one 4th-order
    // Linkwitz-Riley branch, whose low and high branches sum to an allpass.
    constexpr double butterworthQ = 0.70710678118654752;

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;

    float followEnvelope (float envelope, float target, float attackCoefficient,
                          float releaseCoefficient) noexcept
    {
        const auto coefficient = target > envelope ? attackCoefficient : releaseCoefficient;
        return coefficient * envelope + (1.0f - coefficient) * target;
    }

}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandTransientShaperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto addShaping = [&layout] (const char* id, const char* name)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("%")
                .withStringFromValueFunction (formatSignedPercent)));
    };

    addShaping (ParamIDs::lowAttack,    "Low Attack");
    addShaping (ParamIDs::lowSustain,   "Low Sustain");
    addShaping (ParamIDs::midAttack,    "Mid Attack");
    addShaping (ParamIDs::midSustain,   "Mid Sustain");
    addShaping (ParamIDs::highAttack,   "High Attack");
    addShaping (ParamIDs::highSustain,  "High Sustain");

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowFrequency, versionHint }, "Low / Mid Split",
        makeLogRange (40.0f, 1000.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highFrequency, versionHint }, "Mid / High Split",
        makeLogRange (1000.0f, 12000.0f, 4000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        makeLogRange (0.5f, 20.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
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

MyFirstMultibandTransientShaperAudioProcessor::MyFirstMultibandTransientShaperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowAttackParameter     = apvts.getRawParameterValue (ParamIDs::lowAttack);
    lowSustainParameter    = apvts.getRawParameterValue (ParamIDs::lowSustain);
    midAttackParameter     = apvts.getRawParameterValue (ParamIDs::midAttack);
    midSustainParameter    = apvts.getRawParameterValue (ParamIDs::midSustain);
    highAttackParameter    = apvts.getRawParameterValue (ParamIDs::highAttack);
    highSustainParameter   = apvts.getRawParameterValue (ParamIDs::highSustain);
    lowFrequencyParameter  = apvts.getRawParameterValue (ParamIDs::lowFrequency);
    highFrequencyParameter = apvts.getRawParameterValue (ParamIDs::highFrequency);
    speedParameter         = apvts.getRawParameterValue (ParamIDs::speed);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandTransientShaperAudioProcessor::~MyFirstMultibandTransientShaperAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandTransientShaperAudioProcessor::prepareToPlay (double sampleRate,
                                                                   int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLowFrequency.reset (sampleRate, smoothingSeconds);
    smoothedHighFrequency.reset (sampleRate, smoothingSeconds);
    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    for (auto& shaping : smoothedShaping)
        shaping.reset (sampleRate, smoothingSeconds);

    smoothedLowFrequency.setCurrentAndTargetValue (lowFrequencyParameter->load());
    smoothedHighFrequency.setCurrentAndTargetValue (highFrequencyParameter->load());
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full output gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    const std::atomic<float>* attackParameters[numBands] = {
        lowAttackParameter, midAttackParameter, highAttackParameter };
    const std::atomic<float>* sustainParameters[numBands] = {
        lowSustainParameter, midSustainParameter, highSustainParameter };

    for (int band = 0; band < numBands; ++band)
        smoothedShaping[(size_t) band].setCurrentAndTargetValue (
            attackParameters[band]->load() * 0.01f - sustainParameters[band]->load() * 0.01f);

    for (auto& splitter : splitters)
        splitter.reset();

    fastEnvelope.fill (0.0f);
    slowEnvelope.fill (0.0f);

    retuneCrossover (sampleRate,
                     smoothedLowFrequency.getCurrentValue(),
                     smoothedHighFrequency.getCurrentValue(),
                     juce::jmin (getTotalNumInputChannels(), maxChannels));
}

void MyFirstMultibandTransientShaperAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandTransientShaperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstMultibandTransientShaperAudioProcessor::retuneCrossover (double sampleRate,
                                                                    float low,
                                                                    float high,
                                                                    int numChannels) noexcept
{
    // The bands are summed, so an inverted pair would cancel instead of split.
    const auto upper = juce::jmax (high, low * 1.5f);

    const auto lowPass   = waives::dsp::lowPass  (sampleRate, low, butterworthQ);
    const auto highPass  = waives::dsp::highPass (sampleRate, low, butterworthQ);
    const auto midPass   = waives::dsp::lowPass  (sampleRate, upper, butterworthQ);
    const auto topPass   = waives::dsp::highPass (sampleRate, upper, butterworthQ);

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto& splitter = splitters[(size_t) channel];
        splitter.low.setCoefficients (lowPass);
        splitter.high.setCoefficients (highPass);
        splitter.upperLow.setCoefficients (midPass);
        splitter.upperHigh.setCoefficients (topPass);
    }
}

//==============================================================================
void MyFirstMultibandTransientShaperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandTransientShaperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandTransientShaperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto speedSeconds = juce::jmax (0.0005f, speedParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    const std::atomic<float>* attackParameters[numBands] = {
        lowAttackParameter, midAttackParameter, highAttackParameter };
    const std::atomic<float>* sustainParameters[numBands] = {
        lowSustainParameter, midSustainParameter, highSustainParameter };

    for (int band = 0; band < numBands; ++band)
    {
        const auto attack  = juce::jlimit (-1.0f, 1.0f, attackParameters[band]->load() * 0.01f);
        const auto sustain = juce::jlimit (-1.0f, 1.0f, sustainParameters[band]->load() * 0.01f);

        // Attack and sustain move the same exponent in opposite directions, so
        // they cancel rather than fight when set to the same amount.
        smoothedShaping[(size_t) band].setTargetValue (attack - sustain);
    }

    smoothedLowFrequency.setTargetValue (lowFrequencyParameter->load());
    smoothedHighFrequency.setTargetValue (highFrequencyParameter->load());
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // Recalculated once per block, never per sample.
    const auto fastAttackCoefficient  = (float) std::exp (-1.0 / (speedSeconds * sampleRate));
    const auto fastReleaseCoefficient = (float) std::exp (-1.0 / (juce::jmax (0.02f, speedSeconds * 8.0f) * sampleRate));
    const auto slowAttackCoefficient  = (float) std::exp (-1.0 / (juce::jmax (0.02f, speedSeconds * 16.0f) * sampleRate));
    const auto slowReleaseCoefficient = (float) std::exp (-1.0 / (0.4 * sampleRate));

    float bandSamples[maxChannels][numBands] = {};

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto low = smoothedLowFrequency.getNextValue();
        const auto high = smoothedHighFrequency.getNextValue();

        if (sample % retuneInterval == 0)
            retuneCrossover (sampleRate, low, high, numChannels);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            splitters[(size_t) channel].split (input, bandSamples[channel]);
        }

        float gains[numBands] = { 1.0f, 1.0f, 1.0f };

        for (int band = 0; band < numBands; ++band)
        {
            auto detector = 0.0f;

            for (int channel = 0; channel < numChannels; ++channel)
                detector = juce::jmax (detector, std::abs (bandSamples[channel][band]));

            fastEnvelope[(size_t) band] = followEnvelope (fastEnvelope[(size_t) band], detector,
                                                          fastAttackCoefficient, fastReleaseCoefficient);
            slowEnvelope[(size_t) band] = followEnvelope (slowEnvelope[(size_t) band], detector,
                                                          slowAttackCoefficient, slowReleaseCoefficient);

            const auto exponent = smoothedShaping[(size_t) band].getNextValue();

            if (exponent > 0.0f || exponent < 0.0f)
            {
                const auto ratio = (fastEnvelope[(size_t) band] + envelopeFloor)
                                       / (slowEnvelope[(size_t) band] + envelopeFloor);

                gains[band] = juce::jlimit (minimumGain, maximumGain, std::pow (ratio, exponent));
            }
        }

        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            auto shaped = 0.0f;

            for (int band = 0; band < numBands; ++band)
                shaped += bandSamples[channel][band] * gains[band];

            shaped *= outputGain;

            buffer.setSample (channel, sample, wet * shaped + (1.0f - wet) * dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandTransientShaperAudioProcessor::createEditor()
{
    return new MyFirstMultibandTransientShaperAudioProcessorEditor (*this);
}

bool MyFirstMultibandTransientShaperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandTransientShaperAudioProcessor::getName() const
{
    return "MyFirstMultibandTransientShaper";
}

bool MyFirstMultibandTransientShaperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandTransientShaperAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandTransientShaperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMultibandTransientShaperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMultibandTransientShaperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandTransientShaperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandTransientShaperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandTransientShaperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandTransientShaperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandTransientShaperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandTransientShaperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandTransientShaperAudioProcessor();
}
