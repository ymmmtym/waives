#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // RBJ peaking EQ. shared/WaivesDsp.h only needs the shelves and the
    // pass filters, so the cabinet keeps its resonant shapes local.
    waives::dsp::Coefficients peaking (double sampleRate, double frequency,
                                       double gainDb, double q) noexcept
    {
        const auto amplitude = std::pow (10.0, gainDb / 40.0);
        const auto omega = 2.0 * 3.14159265358979323846
                           * waives::dsp::clampFrequency (sampleRate, frequency) / sampleRate;
        const auto alpha = std::sin (omega) / (2.0 * std::max (0.05, q));
        const auto cosine = std::cos (omega);

        return waives::dsp::normalise (1.0 + alpha * amplitude,
                                       -2.0 * cosine,
                                       1.0 - alpha * amplitude,
                                       1.0 + alpha / amplitude,
                                       -2.0 * cosine,
                                       1.0 - alpha / amplitude);
    }

    struct CabinetSpec
    {
        const char* name;
        double highPassHz;
        double lowPassHz;
        double resonanceHz;
        double resonanceDb;
        double resonanceQ;
        double dipHz;
        double dipDb;
        double dipQ;
        double presenceHz;
        double presenceDb;
        double presenceQ;
    };

    constexpr CabinetSpec cabinetSpecs[] = {
        { "1x12 Open",   95.0, 6500.0, 110.0, 3.0, 1.3, 700.0, -3.0, 1.0, 3200.0, 2.0, 1.1 },
        { "2x12 Closed", 80.0, 5200.0,  95.0, 4.0, 1.4, 850.0, -4.0, 1.1, 2800.0, 3.0, 1.2 },
        { "4x12 Closed", 75.0, 4500.0,  85.0, 5.0, 1.5, 900.0, -5.0, 1.2, 2600.0, 3.5, 1.2 },
        { "1x15 Bass",   38.0, 3800.0,  62.0, 4.0, 1.4, 450.0, -2.0, 1.0, 1800.0, 1.0, 1.0 },
    };

    static_assert (sizeof (cabinetSpecs) / sizeof (cabinetSpecs[0])
                       == (size_t) MyFirstCabinetSimAudioProcessor::numCabinetModels,
                   "the cabinet table and numCabinetModels must stay the same length");

    // Recomputing the five-stage chain every 32 samples keeps a mic move smooth
    // without ten trig-heavy coefficient sets per sample.
    constexpr int coefficientInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCabinetSimAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    juce::StringArray cabinetNames;

    for (const auto& spec : cabinetSpecs)
        cabinetNames.add (spec.name);

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::model, versionHint }, "Cabinet", cabinetNames, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mic, versionHint }, "Mic Position",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.01f }, 0.0f,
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

MyFirstCabinetSimAudioProcessor::MyFirstCabinetSimAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    modelParameter  = apvts.getRawParameterValue (ParamIDs::model);
    micParameter    = apvts.getRawParameterValue (ParamIDs::mic);
    driveParameter  = apvts.getRawParameterValue (ParamIDs::drive);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCabinetSimAudioProcessor::~MyFirstCabinetSimAudioProcessor() = default;

//==============================================================================
void MyFirstCabinetSimAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMic.reset (sampleRate, 0.02);
    smoothedMic.setCurrentAndTargetValue (micParameter->load() * 0.01f);

    smoothedDriveDb.reset (sampleRate, 0.02);
    smoothedDriveDb.setCurrentAndTargetValue (driveParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    currentModel = -1;
    applyCabinet ((int) std::lround (modelParameter->load()),
                  smoothedMic.getCurrentValue(), true);
}

void MyFirstCabinetSimAudioProcessor::releaseResources()
{
}

bool MyFirstCabinetSimAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstCabinetSimAudioProcessor::applyCabinet (int model, float micPosition,
                                                    bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto index = std::clamp (model, 0, numCabinetModels - 1);
    const auto& spec = cabinetSpecs[index];
    const auto mic = std::clamp (micPosition, 0.0f, 1.0f);

    // Closer to the dust cap (mic 0) is brighter; moving to the cone edge
    // (mic 1) rolls the top end off and softens the presence peak.
    const auto lowPassHz = spec.lowPassHz * (1.25 - 0.55 * (double) mic);
    const auto presenceDb = spec.presenceDb * (1.0 - 0.6 * (double) mic);
    const auto resonanceDb = spec.resonanceDb * (1.0 + 0.25 * (double) mic);

    const std::array<waives::dsp::Coefficients, filtersPerChannel> coefficients = {
        waives::dsp::highPass (sampleRate, spec.highPassHz, 0.707),
        peaking (sampleRate, spec.resonanceHz, resonanceDb, spec.resonanceQ),
        peaking (sampleRate, spec.dipHz, spec.dipDb, spec.dipQ),
        peaking (sampleRate, spec.presenceHz, presenceDb, spec.presenceQ),
        waives::dsp::lowPass (sampleRate, lowPassHz, 0.707),
    };

    for (auto& chain : filters)
    {
        for (size_t stage = 0; stage < chain.size(); ++stage)
        {
            chain[stage].setCoefficients (coefficients[stage]);

            if (resetState)
                chain[stage].reset();
        }
    }

    currentModel = index;
}

//==============================================================================
void MyFirstCabinetSimAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCabinetSimAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCabinetSimAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto model = std::clamp ((int) std::lround (modelParameter->load()),
                                   0, numCabinetModels - 1);

    if (model != currentModel)
        applyCabinet (model, smoothedMic.getCurrentValue(), true);

    smoothedMic.setTargetValue (micParameter->load() * 0.01f);
    smoothedDriveDb.setTargetValue (driveParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());
    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, (int) filters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mic = smoothedMic.getNextValue();
        const auto driveDb = smoothedDriveDb.getNextValue();
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue() * smoothedMix.getNextValue();

        if (sample % coefficientInterval == 0)
            applyCabinet (currentModel, mic, false);

        // A zero-drive setting must stay an exact pass-through into the
        // cabinet, so the saturator is skipped rather than fed a gain of 1.
        const auto driveGain = juce::Decibels::decibelsToGain (driveDb);
        const auto saturate = driveDb > 0.01f;

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            auto value = saturate ? std::tanh (dry * driveGain) / driveGain : dry;

            for (auto& stage : filters[(size_t) channel])
                value = stage.processSample (value);

            value *= outputGain;

            buffer.setSample (channel, sample, dry + wet * (value - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCabinetSimAudioProcessor::createEditor()
{
    return new MyFirstCabinetSimAudioProcessorEditor (*this);
}

bool MyFirstCabinetSimAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCabinetSimAudioProcessor::getName() const
{
    return "MyFirstCabinetSim";
}

bool MyFirstCabinetSimAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCabinetSimAudioProcessor::producesMidi() const { return false; }
bool MyFirstCabinetSimAudioProcessor::isMidiEffect() const { return false; }
double MyFirstCabinetSimAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCabinetSimAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCabinetSimAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCabinetSimAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCabinetSimAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCabinetSimAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCabinetSimAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCabinetSimAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCabinetSimAudioProcessor();
}
