#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaivesDsp.h"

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
    juce::String formatHertz (float hertz, int)
    {
        // The unit is chosen after rounding, not before: 999.96 Hz would print
        // as "1000.0 Hz", which parses back as 1000 Hz and prints as "1.00 kHz".
        const auto rounded = std::round (hertz * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 1) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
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

    constexpr float silenceFloor = 1.0e-9f;
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Cutoff is recomputed every few samples: the modulation is slow enough
    // that this is inaudible, and tan() per sample is not free.
    constexpr int cutoffUpdateInterval = 16;

    constexpr int filterTypeLowPass  = 0;
    constexpr int filterTypeBandPass = 1;
    constexpr int filterTypeHighPass = 2;

    // juce::dsp::StateVariableTPTFilter calls its resonance parameter Q, and
    // dividing by zero there silences the output. 0 % maps to a gentle Q of 0.5
    // and 100 % to a pronounced Q of 10, so the whole knob is usable.
    float resonanceFromPercent (float percent) noexcept
    {
        const auto normalised = juce::jlimit (0.0f, 1.0f, percent * 0.01f);
        return 0.5f + 9.5f * normalised * normalised;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::cutoff, versionHint }, "Cutoff",
        makeLogRange (20.0f, 20000.0f, 1000.0f), 800.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::filterType, versionHint }, "Type",
        juce::StringArray { "Low Pass", "Band Pass", "High Pass" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::envAmount, versionHint }, "Env Amount",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::envAttack, versionHint }, "Env Attack",
        makeLogRange (0.1f, 200.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::envRelease, versionHint }, "Env Release",
        makeLogRange (5.0f, 2000.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lfoRate, versionHint }, "LFO Rate",
        makeLogRange (0.05f, 20.0f, 1.0f), 1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lfoDepth, versionHint }, "LFO Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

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

MyFirstAutoFilterAudioProcessor::MyFirstAutoFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    cutoffParameter     = apvts.getRawParameterValue (ParamIDs::cutoff);
    resonanceParameter  = apvts.getRawParameterValue (ParamIDs::resonance);
    filterTypeParameter = apvts.getRawParameterValue (ParamIDs::filterType);
    envAmountParameter  = apvts.getRawParameterValue (ParamIDs::envAmount);
    envAttackParameter  = apvts.getRawParameterValue (ParamIDs::envAttack);
    envReleaseParameter = apvts.getRawParameterValue (ParamIDs::envRelease);
    lfoRateParameter    = apvts.getRawParameterValue (ParamIDs::lfoRate);
    lfoDepthParameter   = apvts.getRawParameterValue (ParamIDs::lfoDepth);
    mixParameter        = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter     = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoFilterAudioProcessor::~MyFirstAutoFilterAudioProcessor() = default;

//==============================================================================
void MyFirstAutoFilterAudioProcessor::applyFilterType (int index)
{
    if (index == currentFilterType)
        return;

    currentFilterType = index;

    filter.setType (index == filterTypeBandPass ? juce::dsp::StateVariableTPTFilterType::bandpass
                   : index == filterTypeHighPass ? juce::dsp::StateVariableTPTFilterType::highpass
                                                 : juce::dsp::StateVariableTPTFilterType::lowpass);

    // The previous topology's state would ring for a moment in the new one.
    filter.reset();
}

void MyFirstAutoFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = (juce::uint32) juce::jmax (1, samplesPerBlock);
    spec.numChannels = (juce::uint32) juce::jmax (1, getTotalNumOutputChannels());

    filter.prepare (spec);
    currentFilterType = -1;
    applyFilterType ((int) filterTypeParameter->load());
    filter.setCutoffFrequency (cutoffParameter->load());
    filter.setResonance (resonanceFromPercent (resonanceParameter->load()));

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full output gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    envelope = 0.0f;
    lfoPhase = 0.0f;
    envelopePeak.store (0.0f, std::memory_order_relaxed);
}

void MyFirstAutoFilterAudioProcessor::releaseResources()
{
}

bool MyFirstAutoFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAutoFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAutoFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    applyFilterType ((int) filterTypeParameter->load());
    filter.setResonance (resonanceFromPercent (resonanceParameter->load()));

    const auto baseCutoff  = juce::jlimit (20.0f, (float) (sampleRate * 0.45), cutoffParameter->load());
    const auto envAmount   = juce::jlimit (-1.0f, 1.0f, envAmountParameter->load() * 0.01f);
    const auto lfoDepth    = juce::jlimit (0.0f, 1.0f, lfoDepthParameter->load() * 0.01f);
    const auto attackSec   = juce::jmax (minimumTimeSeconds, envAttackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, envReleaseParameter->load() * 0.001f);
    const auto lfoIncrement = (float) (lfoRateParameter->load() / sampleRate);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // One-pole coefficients for the envelope's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    const auto maximumCutoff = (float) (sampleRate * 0.45);

    float peakEnvelope = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel drives the filter, so the
        // image does not shift when only one side is loud.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        const auto coefficient = detector > envelope ? attackCoefficient : releaseCoefficient;
        envelope = coefficient * envelope + (1.0f - coefficient) * detector;

        const auto lfoValue = std::sin (lfoPhase * juce::MathConstants<float>::twoPi);
        lfoPhase += lfoIncrement;

        if (lfoPhase >= 1.0f)
            lfoPhase -= 1.0f;

        // Envelope opens the filter by up to five octaves; the LFO swings it
        // four octaves either way. Both are added in octaves so the movement
        // sounds even across the range.
        if (sample % cutoffUpdateInterval == 0)
        {
            const auto octaves = envAmount * 5.0f * envelope + lfoDepth * 4.0f * lfoValue;
            const auto modulated = juce::jlimit (20.0f, maximumCutoff,
                                                 baseCutoff * std::exp2 (octaves));

            filter.setCutoffFrequency (modulated);
        }

        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto dryGain = 1.0f - wet;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = filter.processSample (channel, dry);

            buffer.setSample (channel, sample,
                              wet * outputGain * filtered + dryGain * dry);
        }

        peakEnvelope = juce::jmax (peakEnvelope, envelope);
    }

    waives::dsp::updatePeak (envelopePeak, peakEnvelope);
}

float MyFirstAutoFilterAudioProcessor::getEnvelopeLevel() const noexcept
{
    return envelopePeak.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoFilterAudioProcessor::createEditor()
{
    return new MyFirstAutoFilterAudioProcessorEditor (*this);
}

bool MyFirstAutoFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAutoFilterAudioProcessor::getName() const
{
    return "MyFirstAutoFilter";
}

bool MyFirstAutoFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAutoFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoFilterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstAutoFilterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAutoFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAutoFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAutoFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoFilterAudioProcessor();
}
