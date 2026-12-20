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

    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }
    juce::String formatRatio (float ratio, int)  { return juce::String (ratio, 1) + " : 1"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, ms < 10.0f ? 1 : 0) + " ms"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

    // The CLAP validator round-trips every parameter through its text, so each
    // custom formatter needs a matching parser that reads the leading number.
    float parseNumber (const juce::String& text) { return text.getFloatValue(); }

    // Detector floor: anything quieter than this is treated as silence.
    constexpr float silenceDb = -100.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 20.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes().withLabel (":1")
            .withStringFromValueFunction (formatRatio)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 200.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 2000.0f, 100.0f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain HPF",
        makeLogRange (20.0f, 500.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstCompressorAudioProcessor::MyFirstCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    sidechainParameter = apvts.getRawParameterValue (ParamIDs::sidechain);
    makeupParameter    = apvts.getRawParameterValue (ParamIDs::makeup);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCompressorAudioProcessor::~MyFirstCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedMakeupGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a fully compressed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedMakeupGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (makeupParameter->load()));

    sidechainLowPass.fill (0.0f);
    smoothedGainDb = 0.0f;
    gainReductionDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedWet.setTargetValue (wetTarget);
    smoothedMakeupGain.setTargetValue (
        juce::Decibels::decibelsToGain (makeupParameter->load()));

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio       = juce::jmax (1.0f, ratioParameter->load());
    const auto kneeDb      = juce::jmax (0.0f, kneeParameter->load());

    // One-pole attack/release on the gain in dB: shorter times give a smaller
    // coefficient and so a faster move toward the target.
    const auto attackCoeff = (float) std::exp (-1.0 / (juce::jmax (0.0001, attackParameter->load() * 0.001) * sampleRate));
    const auto releaseCoeff = (float) std::exp (-1.0 / (juce::jmax (0.001, releaseParameter->load() * 0.001) * sampleRate));

    // High-pass the detector so a bass-heavy mix does not duck the whole
    // signal on every kick.
    const auto sidechainAlpha = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                                         * sidechainParameter->load() / sampleRate));

    const auto slope = 1.0f / ratio - 1.0f;   // <= 0, the dB per dB above threshold

    auto maximumReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // High-pass each channel before rectifying: filtering the envelope
        // instead would strip its DC and under-read the level.
        auto detect = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            auto& lowPass = sidechainLowPass[(size_t) juce::jmin (channel, 1)];

            lowPass += sidechainAlpha * (input - lowPass);
            detect = juce::jmax (detect, std::abs (input - lowPass));
        }

        const auto levelDb = juce::Decibels::gainToDecibels (detect, silenceDb);
        const auto over = levelDb - thresholdDb;

        auto targetGainDb = 0.0f;

        if (kneeDb > 0.0f && 2.0f * over < -kneeDb)
        {
            targetGainDb = 0.0f;
        }
        else if (kneeDb > 0.0f && 2.0f * std::abs (over) <= kneeDb)
        {
            // Quadratic soft knee: the slope reaches `slope` exactly at the
            // top of the knee, so the curve stays continuous.
            const auto kneePosition = over + kneeDb * 0.5f;
            targetGainDb = slope * kneePosition * kneePosition / (2.0f * kneeDb);
        }
        else
        {
            targetGainDb = slope * over;
        }

        targetGainDb = juce::jmin (0.0f, targetGainDb);

        const auto coefficient = targetGainDb < smoothedGainDb ? attackCoeff : releaseCoeff;
        smoothedGainDb = coefficient * smoothedGainDb + (1.0f - coefficient) * targetGainDb;

        maximumReductionDb = juce::jmax (maximumReductionDb, -smoothedGainDb);

        const auto wet = smoothedWet.getNextValue();
        const auto makeupGain = smoothedMakeupGain.getNextValue();
        const auto gain = juce::Decibels::decibelsToGain (smoothedGainDb) * makeupGain;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            // Mix at 0 % is bit-exact dry: the wet term vanishes completely.
            buffer.setSample (channel, sample, dry + (dry * gain - dry) * wet);
        }
    }

    gainReductionDb.store (maximumReductionDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCompressorAudioProcessor::createEditor()
{
    return new MyFirstCompressorAudioProcessorEditor (*this);
}

bool MyFirstCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCompressorAudioProcessor::getName() const
{
    return "MyFirstCompressor";
}

bool MyFirstCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstCompressorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCompressorAudioProcessor();
}
