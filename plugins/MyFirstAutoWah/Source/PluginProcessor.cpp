#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatDecibels (float db, int)    { return juce::String (db, 2) + " dB"; }
    juce::String formatHertz (float hertz, int)    { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatOctaves (float octaves, int) { return juce::String (octaves, 2) + " oct"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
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

    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Retuning the biquad is the expensive part (sin/cos), so it happens in
    // fixed-size chunks rather than every sample. 32 samples at 48 kHz is
    // 0.67 ms, fast enough to track the envelope without zipper noise.
    constexpr int retuneIntervalSamples = 32;

    constexpr float minimumCutoffHz = 20.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoWahAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (80.0f, 4000.0f, 500.0f), 300.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 4.0f, 0.01f }, 2.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatOctaves)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.5f, 12.0f, 0.01f }, 4.0f,
        juce::AudioParameterFloatAttributes()));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.5f, 100.0f, 5.0f), 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 1000.0f, 200.0f), 180.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAutoWahAudioProcessor::MyFirstAutoWahAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter   = apvts.getRawParameterValue (ParamIDs::frequency);
    rangeParameter       = apvts.getRawParameterValue (ParamIDs::range);
    resonanceParameter   = apvts.getRawParameterValue (ParamIDs::resonance);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    attackParameter      = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter     = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter         = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter      = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoWahAudioProcessor::~MyFirstAutoWahAudioProcessor() = default;

//==============================================================================
void MyFirstAutoWahAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    smoothedOutput.reset (sampleRate, rampSeconds);
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    for (auto& filter : filters)
        filter.reset();

    lastCutoff = -1.0f;
    lastQ = -1.0f;
    envelope = 0.0f;
    currentCutoff.store (0.0f, std::memory_order_relaxed);
}

void MyFirstAutoWahAudioProcessor::releaseResources()
{
}

bool MyFirstAutoWahAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstAutoWahAudioProcessor::retuneFilters (double sampleRate, float cutoff, float q)
{
    // The biquad keeps its state across retunes: resetting it every 32 samples
    // would produce a click and discard the resonant tail.
    if (std::abs (cutoff - lastCutoff) < 0.01f && std::abs (q - lastQ) < 1.0e-4f)
        return;

    lastCutoff = cutoff;
    lastQ = q;

    const auto coefficients = waives::dsp::bandPass (sampleRate, (double) cutoff, (double) q);

    for (auto& filter : filters)
        filter.setCoefficients (coefficients);
}

//==============================================================================
void MyFirstAutoWahAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoWahAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAutoWahAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto baseFrequency = juce::jlimit (minimumCutoffHz,
                                             (float) (sampleRate * 0.45),
                                             frequencyParameter->load());
    const auto rangeOctaves = juce::jmax (0.0f, rangeParameter->load());
    const auto q = juce::jlimit (0.5f, 12.0f, resonanceParameter->load());
    const auto sensitivityGain = juce::Decibels::decibelsToGain (sensitivityParameter->load());
    const auto attackSec = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    // One-pole coefficients for the envelope. Recalculated per block, never per
    // sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    const auto maxFilteredChannels = (int) filters.size();

    // Force the first chunk to install fresh coefficients for this block.
    lastCutoff = -1.0f;
    lastQ = -1.0f;

    float cutoff = baseFrequency;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel sweeps both filters, so
        // the stereo image does not wobble.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        detector *= sensitivityGain;

        const auto coefficient = detector > envelope ? attackCoefficient : releaseCoefficient;
        envelope = detector + coefficient * (envelope - detector);

        const auto sweep = juce::jlimit (0.0f, 1.0f, envelope);
        cutoff = juce::jlimit (minimumCutoffHz,
                               (float) (sampleRate * 0.45),
                               baseFrequency * std::pow (2.0f, rangeOctaves * sweep));

        if (sample % retuneIntervalSamples == 0)
            retuneFilters (sampleRate, cutoff, q);

        const auto mix = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wet = channel < maxFilteredChannels
                                 ? filters[(size_t) channel].processSample (dry)
                                 : dry;

            // Output trim belongs to the effect, not the dry path: at mix 0 the
            // output is the untouched input even when the trim is not 0 dB.
            buffer.setSample (channel, sample, dry + (wet * outputGain - dry) * mix);
        }
    }

    currentCutoff.store (cutoff, std::memory_order_relaxed);
}

//==============================================================================
const juce::String MyFirstAutoWahAudioProcessor::getName() const
{
    return "MyFirstAutoWah";
}

bool MyFirstAutoWahAudioProcessor::acceptsMidi() const   { return false; }
bool MyFirstAutoWahAudioProcessor::producesMidi() const  { return false; }
bool MyFirstAutoWahAudioProcessor::isMidiEffect() const  { return false; }
double MyFirstAutoWahAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int MyFirstAutoWahAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoWahAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoWahAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoWahAudioProcessor::getProgramName (int) { return {}; }
void MyFirstAutoWahAudioProcessor::changeProgramName (int, const juce::String&) {}

juce::AudioProcessorEditor* MyFirstAutoWahAudioProcessor::createEditor()
{
    return new MyFirstAutoWahAudioProcessorEditor (*this);
}

bool MyFirstAutoWahAudioProcessor::hasEditor() const { return true; }

//==============================================================================
void MyFirstAutoWahAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto state = apvts.copyState(); state.isValid())
    {
        std::unique_ptr<juce::XmlElement> xml (state.createXml());

        if (xml != nullptr)
            copyXmlToBinary (*xml, destData);
    }
}

void MyFirstAutoWahAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoWahAudioProcessor();
}
