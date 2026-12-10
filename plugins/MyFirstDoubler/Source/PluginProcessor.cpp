#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr double maxDelaySeconds = 0.07;   // 40 ms time + 20 ms spread + drift margin
    constexpr double maxDriftSeconds = 0.0008; // full drift is a little under 1 ms

    // A range whose 0..1 midpoint lands on `centre`, i.e. a log-style control.
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float milliseconds, int) { return juce::String (milliseconds, 1) + " ms"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 2) + " Hz"; }
    juce::String formatTone (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }
    float parseMilliseconds (const juce::String& text) { return text.trim().getFloatValue(); }
    float parseHertz (const juce::String& text) { return text.trim().getFloatValue(); }
    float parseTone (const juce::String& text) { return text.trim().getFloatValue(); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDoublerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        juce::NormalisableRange<float> { 5.0f, 40.0f, 0.1f }, 18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 20.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drift, versionHint }, "Drift",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.05f, 2.0f, 0.3f), 0.25f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        makeLogRange (500.0f, 20000.0f, 4000.0f), 9000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatTone)
            .withValueFromStringFunction (parseTone)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDoublerAudioProcessor::MyFirstDoublerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    timeParameter   = apvts.getRawParameterValue (ParamIDs::time);
    spreadParameter = apvts.getRawParameterValue (ParamIDs::spread);
    driftParameter  = apvts.getRawParameterValue (ParamIDs::drift);
    rateParameter   = apvts.getRawParameterValue (ParamIDs::rate);
    toneParameter   = apvts.getRawParameterValue (ParamIDs::tone);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDoublerAudioProcessor::~MyFirstDoublerAudioProcessor() = default;

//==============================================================================
void MyFirstDoublerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;

    const auto numChannels = juce::jmax (1, getTotalNumOutputChannels());

    maxDelaySamples = (int) std::ceil (currentSampleRate * maxDelaySeconds) + 4;
    delayBuffer.setSize (numChannels, maxDelaySamples);
    delayBuffer.clear();
    writeIndex = 0;
    lfoPhase = 0.0;
    toneState = { 0.0f, 0.0f };
    toneUpdateCounter = 0;

    const auto rate = currentSampleRate;
    constexpr double rampSeconds = 0.02;

    smoothedBaseSamples.reset (rate, rampSeconds);
    smoothedSpreadSamples.reset (rate, rampSeconds);
    smoothedDriftSamples.reset (rate, rampSeconds);
    smoothedWet.reset (rate, rampSeconds);
    smoothedToneHertz.reset (rate, rampSeconds);

    // A session saved with the bypass engaged starts silent on the wet path,
    // so the first block does not ramp down from full double.
    readSmoothedTargets (bypassParameter->load() > 0.5f);
    smoothedBaseSamples.setCurrentAndTargetValue (smoothedBaseSamples.getTargetValue());
    smoothedSpreadSamples.setCurrentAndTargetValue (smoothedSpreadSamples.getTargetValue());
    smoothedDriftSamples.setCurrentAndTargetValue (smoothedDriftSamples.getTargetValue());
    smoothedWet.setCurrentAndTargetValue (smoothedWet.getTargetValue());
    smoothedToneHertz.setCurrentAndTargetValue (smoothedToneHertz.getTargetValue());

    const auto clampedTone = juce::jlimit (20.0f, (float) (rate * 0.49),
                                           toneParameter->load());
    const auto omega = 2.0 * juce::MathConstants<double>::pi * (double) clampedTone / rate;
    toneCoefficient = (float) (1.0 - std::exp (-omega));
}

void MyFirstDoublerAudioProcessor::releaseResources()
{
}

bool MyFirstDoublerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDoublerAudioProcessor::readSmoothedTargets (bool bypassed)
{
    const auto rate = (float) currentSampleRate;

    smoothedBaseSamples.setTargetValue (timeParameter->load() * 0.001f * rate);
    smoothedSpreadSamples.setTargetValue (spreadParameter->load() * 0.001f * rate);

    const auto driftAmount = driftParameter->load() * 0.01f;
    smoothedDriftSamples.setTargetValue (driftAmount * (float) maxDriftSeconds * rate);
    smoothedToneHertz.setTargetValue (toneParameter->load());

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
}

void MyFirstDoublerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDoublerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDoublerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0 || maxDelaySamples <= 0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    readSmoothedTargets (bypassed);

    const auto rateHz = juce::jlimit (0.01f, 10.0f, rateParameter->load());
    const auto phaseIncrement = (double) rateHz / currentSampleRate;
    const auto lastIndex = maxDelaySamples - 2;
    const auto maxDelay = (float) lastIndex;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto baseSamples   = smoothedBaseSamples.getNextValue();
        const auto spreadSamples = smoothedSpreadSamples.getNextValue();
        const auto driftSamples  = smoothedDriftSamples.getNextValue();
        const auto wet           = smoothedWet.getNextValue();
        const auto toneHertz     = smoothedToneHertz.getNextValue();

        if (++toneUpdateCounter >= 16)
        {
            toneUpdateCounter = 0;

            const auto clampedTone = juce::jlimit (20.0f, (float) (currentSampleRate * 0.49), toneHertz);
            const auto omega = 2.0 * juce::MathConstants<double>::pi
                               * (double) clampedTone / currentSampleRate;
            toneCoefficient = (float) (1.0 - std::exp (-omega));
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto channelIndex = channel % 2;
            const auto input = buffer.getSample (channel, sample);

            delayBuffer.setSample (channel, writeIndex, input);

            // A small phase offset between left and right keeps the two drift
            // cycles from moving together, which is what makes the double read
            // as two takes rather than one modulated copy.
            const auto phase = lfoPhase + 0.37 * (double) channelIndex;
            const auto lfo = std::sin (juce::MathConstants<double>::twoPi * phase);

            const auto delay = juce::jlimit (
                1.0f, maxDelay,
                baseSamples
                    + (channelIndex == 1 ? spreadSamples : 0.0f)
                    + driftSamples * (float) lfo);

            auto readPosition = (float) writeIndex - delay;

            while (readPosition < 0.0f)
                readPosition += (float) maxDelaySamples;

            const auto index0 = (int) readPosition;
            const auto fraction = readPosition - (float) index0;
            auto index1 = index0 + 1;

            if (index1 >= maxDelaySamples)
                index1 = 0;

            const auto tap0 = delayBuffer.getSample (channel, index0);
            const auto tap1 = delayBuffer.getSample (channel, index1);
            const auto tap = tap0 + fraction * (tap1 - tap0);

            auto& state = toneState[(size_t) channelIndex];
            state += toneCoefficient * (tap - state);
            const auto wetSample = state;

            // Exact endpoints keep the 0 % / 100 % paths free of interpolation
            // error: 0 % is the untouched input, 100 % is the wet tap alone.
            const auto output = wet <= 0.0f ? input
                              : wet >= 1.0f ? wetSample
                                            : input + wet * (wetSample - input);

            buffer.setSample (channel, sample, output);
        }

        if (++writeIndex >= maxDelaySamples)
            writeIndex = 0;

        lfoPhase += phaseIncrement;

        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDoublerAudioProcessor::createEditor()
{
    return new MyFirstDoublerAudioProcessorEditor (*this);
}

bool MyFirstDoublerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDoublerAudioProcessor::getName() const
{
    return "MyFirstDoubler";
}

bool MyFirstDoublerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDoublerAudioProcessor::producesMidi() const { return false; }
bool MyFirstDoublerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDoublerAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstDoublerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDoublerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDoublerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDoublerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDoublerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDoublerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDoublerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDoublerAudioProcessor();
}
