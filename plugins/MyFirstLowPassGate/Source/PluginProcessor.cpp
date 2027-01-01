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

    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, hertz < 100.0f ? 1 : 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    // "ms" has to be tested before "s": every "20 ms" also ends in "s".
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 2 : 0) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("ms") ? numeric : numeric * 1000.0f;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 1) + " dB"; }

    // Full depth at 100 % sweeps the corner six octaves, which is enough to go
    // from a closed thud to an open hit at any base setting.
    constexpr float maximumDepthOctaves = 6.0f;

    // The opto voltage is refreshed per sample but the filter coefficients are
    // not: one tan() per 32 samples is plenty and keeps the sweep smooth.
    constexpr int controlInterval = 32;
}

//==============================================================================
void MyFirstLowPassGateAudioProcessor::LowPass::setCutoff (float hertz, float q,
                                                           float sampleRate) noexcept
{
    const auto corner = juce::jlimit (10.0f, sampleRate * 0.49f, hertz);
    const auto g = (float) std::tan (juce::MathConstants<double>::pi * (double) corner
                                     / (double) sampleRate);
    const auto k = 1.0f / juce::jmax (0.5f, q);

    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void MyFirstLowPassGateAudioProcessor::LowPass::reset() noexcept
{
    ic1 = 0.0f;
    ic2 = 0.0f;
}

float MyFirstLowPassGateAudioProcessor::LowPass::processSample (float x, float drive) noexcept
{
    // Dividing by the drive keeps the small-signal gain at unity, so raising
    // the resonance colours the corner without making the whole gate louder.
    const auto input = std::tanh (drive * x) / drive;

    const auto v3 = input - ic2;
    const auto v1 = a1 * ic1 + a2 * v3;
    const auto v2 = ic2 + a2 * ic1 + a3 * v3;

    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;

    return v2;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLowPassGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::cutoff, versionHint }, "Cutoff",
        makeLogRange (20.0f, 8000.0f, 300.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 5.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (10.0f, 3000.0f, 300.0f), 350.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::mode, versionHint }, "Mode",
        juce::StringArray { "Both", "VCA", "Filter" }, 0));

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

MyFirstLowPassGateAudioProcessor::MyFirstLowPassGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    cutoffParameter      = apvts.getRawParameterValue (ParamIDs::cutoff);
    depthParameter       = apvts.getRawParameterValue (ParamIDs::depth);
    attackParameter      = apvts.getRawParameterValue (ParamIDs::attack);
    decayParameter       = apvts.getRawParameterValue (ParamIDs::decay);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    resonanceParameter   = apvts.getRawParameterValue (ParamIDs::resonance);
    modeParameter        = apvts.getRawParameterValue (ParamIDs::mode);
    mixParameter         = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter      = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLowPassGateAudioProcessor::~MyFirstLowPassGateAudioProcessor() = default;

//==============================================================================
void MyFirstLowPassGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto& filter : filters)
        filter.reset();

    envelope = 0.0f;
    controlCounter = 0;
    envelopeMeter.store (0.0f, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
}

void MyFirstLowPassGateAudioProcessor::releaseResources()
{
}

bool MyFirstLowPassGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLowPassGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLowPassGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLowPassGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    // The gate has no feedback, but the VCA sits at -80 dB or lower between
    // hits, which is exactly where denormals appear.
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedWet.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto sampleRateF = (float) sampleRate;

    // One-pole coefficients: the opto responds quickly to light and slowly to
    // darkness, which is the asymmetry that makes it sound like a vactrol.
    const auto attackSamples = juce::jmax (0.1f, attackParameter->load()) * 0.001f * sampleRateF;
    const auto decaySamples  = juce::jmax (1.0f, decayParameter->load()) * 0.001f * sampleRateF;

    const auto attackCoefficient = 1.0f - std::exp (-1.0f / juce::jmax (1.0f, attackSamples));
    const auto decayCoefficient  = 1.0f - std::exp (-1.0f / decaySamples);

    const auto sensitivityGain = juce::Decibels::decibelsToGain (sensitivityParameter->load());

    const auto resonance = juce::jlimit (0.0f, 1.0f, resonanceParameter->load() * 0.01f);
    const auto qualityFactor = 0.5f + 7.5f * resonance;

    // Drive tracks the resonance: the self-oscillating end of the range needs
    // the saturating feedback path to stay bounded.
    const auto drive = 1.0f + 4.0f * resonance;

    const auto baseCutoff    = juce::jlimit (20.0f, 8000.0f, cutoffParameter->load());
    const auto depthOctaves  = juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f)
                               * maximumDepthOctaves;

    const auto mode = (int) modeParameter->load();   // 0 Both, 1 VCA, 2 Filter
    const auto vcaActive    = mode != 2;
    const auto filterActive = mode != 1;

    float hertz = baseCutoff;
    float vcaGain = 1.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        // Linked detection: the louder channel drives one envelope for both, so
        // the image does not wander as the level changes.
        float level = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            level = juce::jmax (level, std::abs (buffer.getSample (channel, sample)));

        level = juce::jlimit (0.0f, 1.0f, level * sensitivityGain);

        envelope += (level - envelope) * (level > envelope ? attackCoefficient
                                                          : decayCoefficient);

        // A photoresistor is not linear in the control voltage; squaring is the
        // cheap version of that curve and it is what makes the gate feel plucky.
        const auto control = envelope * envelope;

        if (controlCounter == 0)
        {
            hertz = baseCutoff * std::exp2 (depthOctaves * envelope);

            if (filterActive)
                for (auto& filter : filters)
                    filter.setCutoff (hertz, qualityFactor, sampleRateF);
        }

        controlCounter = (controlCounter + 1) % controlInterval;

        vcaGain = vcaActive ? control : 1.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            auto shaped = dry;

            if (filterActive)
                shaped = filters[(size_t) (channel % 2)].processSample (dry, drive);

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + shaped * vcaGain * wet * outputGain);
        }
    }

    envelopeMeter.store (envelope, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLowPassGateAudioProcessor::createEditor()
{
    return new MyFirstLowPassGateAudioProcessorEditor (*this);
}

bool MyFirstLowPassGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLowPassGateAudioProcessor::getName() const
{
    return "MyFirstLowPassGate";
}

bool MyFirstLowPassGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLowPassGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstLowPassGateAudioProcessor::isMidiEffect() const { return false; }

// The VCA follows the opto voltage, so the tail is as long as the decay range.
double MyFirstLowPassGateAudioProcessor::getTailLengthSeconds() const { return 3.0; }

//==============================================================================
int MyFirstLowPassGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLowPassGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLowPassGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLowPassGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLowPassGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLowPassGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLowPassGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLowPassGateAudioProcessor();
}
