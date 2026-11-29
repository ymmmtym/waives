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

    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 1) + " ms"; }
    juce::String formatRatio (float ratio, int)     { return juce::String (ratio, 1) + ":1"; }

    juce::String formatFrequency (float hz, int)
    {
        if (std::round (hz) >= 1000.0f)
            return juce::String (hz / 1000.0f, 2) + " kHz";

        return juce::String (hz, 0) + " Hz";
    }

    float parseFrequency (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    // 20 ms of smoothing on the gains that scale the whole signal; the gain
    // reduction itself is smoothed by the attack and release times.
    constexpr double gainSmoothingSeconds = 0.02;

    constexpr float minimumLevelDb = -120.0f;

    struct FactoryPreset
    {
        const char* name;
        float thresholdDb;
        float ratio;
        float attackMs;
        float releaseMs;
        float kneeDb;
        float sidechainHz;
        float makeupDb;
        float mixPercent;
    };

    constexpr FactoryPreset factoryPresets[] = {
        { "Default",       -18.0f,  4.0f,  10.0f,  150.0f,  6.0f,  80.0f,  0.0f, 100.0f },
        { "Glue bus",      -22.0f,  2.0f,  30.0f,  300.0f, 10.0f,  80.0f,  2.0f, 100.0f },
        { "Drum punch",    -20.0f,  4.0f,   3.0f,   90.0f,  4.0f, 120.0f,  4.0f, 100.0f },
        { "Vocal level",   -26.0f,  3.0f,   8.0f,  180.0f,  8.0f, 150.0f,  4.0f, 100.0f },
        { "Parallel crush", -30.0f, 10.0f,   1.0f,   60.0f,  2.0f,  60.0f,  6.0f,  45.0f },
    };

    constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBusCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.01f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        makeLogRange (1.0f, 20.0f, 4.0f), 4.0f,
        juce::AudioParameterFloatAttributes().withLabel (":1")
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 200.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 2000.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain HPF",
        makeLogRange (20.0f, 500.0f, 100.0f), 80.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatFrequency)
            .withValueFromStringFunction (parseFrequency)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { -12.0f, 24.0f, 0.01f }, 0.0f,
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

MyFirstBusCompressorAudioProcessor::MyFirstBusCompressorAudioProcessor()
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

MyFirstBusCompressorAudioProcessor::~MyFirstBusCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstBusCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    attackCoefficient  = smoothingCoefficient (attackParameter->load(), sampleRate);
    releaseCoefficient = smoothingCoefficient (releaseParameter->load(), sampleRate);

    sidechainHz = sidechainParameter->load();
    sidechainFilter.setCoefficients (waives::dsp::highPass (sampleRate, (double) sidechainHz, 0.707));
    sidechainFilter.reset();

    currentGainReductionDb = 0.0f;

    // Start on the current settings rather than ramping in from a default, so
    // the first block after a prepare is already the sound the host asked for.
    const auto wet = bypassParameter->load() > 0.5f ? 0.0f : mixParameter->load() * 0.01f;

    smoothedWet.reset (sampleRate, gainSmoothingSeconds);
    smoothedWet.setCurrentAndTargetValue (wet);

    smoothedMakeupDb.reset (sampleRate, gainSmoothingSeconds);
    smoothedMakeupDb.setCurrentAndTargetValue (makeupParameter->load());
}

void MyFirstBusCompressorAudioProcessor::releaseResources() {}

bool MyFirstBusCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    if (input.isDisabled() || output.isDisabled())
        return false;

    return input == output && (input == juce::AudioChannelSet::mono()
                               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
float MyFirstBusCompressorAudioProcessor::smoothingCoefficient (float timeMs, double sampleRate) noexcept
{
    const auto samples = std::max (1.0, (double) timeMs * 0.001 * sampleRate);

    return (float) std::exp (-1.0 / samples);
}

float MyFirstBusCompressorAudioProcessor::gainReductionFor (float levelDb, float thresholdDb,
                                                           float ratio, float kneeDb) noexcept
{
    const auto overshoot = levelDb - thresholdDb;
    const auto slope = 1.0f / std::max (1.0f, ratio) - 1.0f;   // always <= 0

    if (kneeDb <= 0.0f)
        return overshoot > 0.0f ? slope * overshoot : 0.0f;

    const auto halfKnee = kneeDb * 0.5f;

    if (overshoot <= -halfKnee)
        return 0.0f;

    if (overshoot >= halfKnee)
        return slope * overshoot;

    // Quadratic interpolation across the knee, continuous with both straight
    // segments at its ends.
    const auto distance = overshoot + halfKnee;
    return slope * distance * distance / (2.0f * kneeDb);
}

void MyFirstBusCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    juce::ignoreUnused (midiMessages);

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    for (int channel = 2; channel < numChannels; ++channel)
        buffer.clear (channel, 0, numSamples);

    if (numSamples == 0 || numChannels == 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    const bool bypassed = bypassParameter->load() > 0.5f;

    // A bypassed plugin still ramps the wet path down rather than jumping, so
    // the crossfade has no click.
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedMakeupDb.setTargetValue (makeupParameter->load());

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio = ratioParameter->load();
    const auto kneeDb = kneeParameter->load();

    attackCoefficient  = smoothingCoefficient (attackParameter->load(), sampleRate);
    releaseCoefficient = smoothingCoefficient (releaseParameter->load(), sampleRate);

    const auto requestedSidechainHz = sidechainParameter->load();

    if (std::abs (requestedSidechainHz - sidechainHz) > 1.0e-3f)
    {
        sidechainHz = requestedSidechainHz;
        sidechainFilter.setCoefficients (waives::dsp::highPass (sampleRate, (double) sidechainHz, 0.707));
    }

    auto* left  = buffer.getWritePointer (0);
    auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

    // 10^(dB/20), written as an exponential so the per-sample conversion is one
    // call instead of two.
    constexpr float decibelToGain = 0.1151292546f;

    float largestReductionDb = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto dryLeft  = left[i];
        const auto dryRight = right != nullptr ? right[i] : dryLeft;

        // Stereo-linked peak detection on the high-passed sum: one gain for both
        // channels, so the image cannot move when one side is louder.
        const auto detected = std::abs (sidechainFilter.processSample (0.5f * (dryLeft + dryRight)));
        const auto levelDb = juce::Decibels::gainToDecibels (detected, minimumLevelDb);

        const auto targetReductionDb = -gainReductionFor (levelDb, thresholdDb, ratio, kneeDb);
        const auto coefficient = targetReductionDb > currentGainReductionDb ? attackCoefficient
                                                                            : releaseCoefficient;

        currentGainReductionDb = coefficient * currentGainReductionDb
                                 + (1.0f - coefficient) * targetReductionDb;

        largestReductionDb = std::max (largestReductionDb, currentGainReductionDb);

        const auto makeupDb = smoothedMakeupDb.getNextValue();
        const auto wet = smoothedWet.getNextValue();
        const auto gain = std::exp ((makeupDb - currentGainReductionDb) * decibelToGain);

        left[i] = wet * (dryLeft * gain) + (1.0f - wet) * dryLeft;

        if (right != nullptr)
            right[i] = wet * (dryRight * gain) + (1.0f - wet) * dryRight;
    }

    gainReductionDb.store (largestReductionDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBusCompressorAudioProcessor::createEditor()
{
    return new MyFirstBusCompressorAudioProcessorEditor (*this);
}

bool MyFirstBusCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBusCompressorAudioProcessor::getName() const
{
    return "MyFirstBusCompressor";
}

bool MyFirstBusCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBusCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstBusCompressorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstBusCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstBusCompressorAudioProcessor::getNumPrograms() { return numFactoryPresets; }

int MyFirstBusCompressorAudioProcessor::getCurrentProgram()
{
    return currentProgram.load (std::memory_order_relaxed);
}

void MyFirstBusCompressorAudioProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return;

    applyFactoryPreset (index);
}

const juce::String MyFirstBusCompressorAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void MyFirstBusCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

void MyFirstBusCompressorAudioProcessor::applyFactoryPreset (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return;

    const auto& preset = factoryPresets[index];

    // Notifying the host keeps its preset display and automation in step.
    const auto apply = [this] (const char* parameterID, float realValue)
    {
        auto* parameter = apvts.getParameter (parameterID);

        jassert (parameter != nullptr);

        if (parameter != nullptr)
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    };

    apply (ParamIDs::threshold, preset.thresholdDb);
    apply (ParamIDs::ratio,     preset.ratio);
    apply (ParamIDs::attack,    preset.attackMs);
    apply (ParamIDs::release,   preset.releaseMs);
    apply (ParamIDs::knee,      preset.kneeDb);
    apply (ParamIDs::sidechain, preset.sidechainHz);
    apply (ParamIDs::makeup,    preset.makeupDb);
    apply (ParamIDs::mix,       preset.mixPercent);

    currentProgram.store (index, std::memory_order_relaxed);
}

//==============================================================================
void MyFirstBusCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("programIndex", getCurrentProgram(), nullptr);

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBusCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    apvts.replaceState (juce::ValueTree::fromXml (*xml));

    const auto index = (int) apvts.state.getProperty ("programIndex", 0);
    currentProgram.store (juce::jlimit (0, numFactoryPresets - 1, index), std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBusCompressorAudioProcessor();
}
