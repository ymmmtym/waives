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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float milliseconds, int) { return juce::String (milliseconds, 0) + " ms"; }
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    // Recomputing the band gains costs a few logarithms, so it runs at this
    // interval; 32 samples at 48 kHz is under a millisecond.
    constexpr int gainInterval = 32;

    constexpr double gainSmoothingSeconds = 0.3;
    constexpr double mixSmoothingSeconds = 0.02;

    // A band more than this far below the loudest one is treated as empty and
    // left alone, so the detector does not chase the noise floor.
    constexpr float activeRangeDb = 30.0f;

    // Lifting a band this far below the loudest one only amplifies crossover
    // leakage: a mid boost would put back the energy the high band just cut.
    constexpr float boostRangeDb = 20.0f;

    // Below this the programme is silence; correcting it would only boost hiss.
    constexpr float silenceFloorDb = -70.0f;

    constexpr double lowCrossoverHz = 200.0;
    constexpr double highCrossoverHz = 4000.0;

    // Share of the total energy each band should carry. "Balanced" is an even
    // three-way split; the other two tilt it towards the low or the high end.
    constexpr float targetShares[3][3] = {
        { 1.0f / 3.0f, 1.0f / 3.0f, 1.0f / 3.0f },
        { 0.45f,       0.35f,       0.20f },
        { 0.30f,       0.35f,       0.35f }
    };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAdaptiveEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        makeLogRange (20.0f, 1000.0f, 250.0f), 250.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::maxGain, versionHint }, "Max gain",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::target, versionHint }, "Target",
        juce::StringArray { "Balanced", "Warm", "Bright" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAdaptiveEQAudioProcessor::MyFirstAdaptiveEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter  = apvts.getRawParameterValue (ParamIDs::amount);
    speedParameter   = apvts.getRawParameterValue (ParamIDs::speed);
    maxGainParameter = apvts.getRawParameterValue (ParamIDs::maxGain);
    targetParameter  = apvts.getRawParameterValue (ParamIDs::target);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAdaptiveEQAudioProcessor::~MyFirstAdaptiveEQAudioProcessor() = default;

//==============================================================================
void MyFirstAdaptiveEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, mixSmoothingSeconds);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);

    smoothedBypass.reset (sampleRate, mixSmoothingSeconds);
    smoothedBypass.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    for (auto& gain : smoothedGainDb)
    {
        gain.reset (sampleRate, gainSmoothingSeconds);
        gain.setCurrentAndTargetValue (0.0f);
    }

    split.prepare (sampleRate);
    split.setCrossovers (lowCrossoverHz, highCrossoverHz);

    bandEnergy = { 0.0f, 0.0f, 0.0f };
}

void MyFirstAdaptiveEQAudioProcessor::releaseResources()
{
}

bool MyFirstAdaptiveEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAdaptiveEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAdaptiveEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAdaptiveEQAudioProcessor::updateGains() noexcept
{
    std::array<float, 3> bandDb {};

    for (size_t band = 0; band < bandDb.size(); ++band)
        bandDb[band] = 10.0f * std::log10 (bandEnergy[band] + 1.0e-12f);

    const auto totalDb = 10.0f * std::log10 (bandEnergy[0] + bandEnergy[1] + bandEnergy[2]
                                             + 1.0e-12f);

    if (totalDb < silenceFloorDb)
    {
        for (auto& gain : smoothedGainDb)
            gain.setTargetValue (0.0f);

        return;
    }

    const auto loudestDb = juce::jmax (bandDb[0], bandDb[1], bandDb[2]);

    std::array<bool, 3> active {};
    float sumDb = 0.0f;
    int activeCount = 0;

    for (size_t band = 0; band < active.size(); ++band)
    {
        active[band] = bandDb[band] > loudestDb - activeRangeDb;

        if (active[band])
        {
            sumDb += bandDb[band];
            ++activeCount;
        }
    }

    if (activeCount == 0)
        return;

    // The reference is the decibel mean of the bands that are present, so a
    // lone band reads as already balanced and nothing is cut.
    const auto meanDb = sumDb / (float) activeCount;

    for (size_t band = 0; band < active.size(); ++band)
    {
        auto targetDb = 0.0f;

        if (active[band])
            targetDb = currentAmount * (meanDb + targetOffsetDb[band] - bandDb[band]);

        if (targetDb > 0.0f && bandDb[band] < loudestDb - boostRangeDb)
            targetDb = 0.0f;

        smoothedGainDb[band].setTargetValue (
            juce::jlimit (-currentMaxGain, currentMaxGain, targetDb));
    }
}

void MyFirstAdaptiveEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto speedSeconds = juce::jmax (0.02f, speedParameter->load() * 0.001f);
    energyCoefficient = 1.0f - std::exp (-1.0f / ((float) sampleRate * speedSeconds));

    currentAmount = juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f);
    currentMaxGain = juce::jmax (0.0f, maxGainParameter->load());

    const auto targetIndex = juce::jlimit (0, 2, (int) std::lround (targetParameter->load()));

    for (size_t band = 0; band < targetOffsetDb.size(); ++band)
        targetOffsetDb[band] = 10.0f * std::log10 (3.0f * targetShares[targetIndex][band]);

    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedBypass.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto processedChannels = juce::jmin (numChannels, 2);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % gainInterval == 0)
            updateGains();

        const auto wet = smoothedMix.getNextValue() * smoothedBypass.getNextValue();

        const auto lowGain  = juce::Decibels::decibelsToGain (smoothedGainDb[0].getNextValue());
        const auto midGain  = juce::Decibels::decibelsToGain (smoothedGainDb[1].getNextValue());
        const auto highGain = juce::Decibels::decibelsToGain (smoothedGainDb[2].getNextValue());

        std::array<float, 3> energy {};

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            float low = 0.0f, mid = 0.0f, high = 0.0f;
            split.processSample (channel, dry, low, mid, high);

            const auto processed = low * lowGain + mid * midGain + high * highGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));

            energy[0] += low * low;
            energy[1] += mid * mid;
            energy[2] += high * high;
        }

        const auto channelScale = 1.0f / (float) processedChannels;

        for (size_t band = 0; band < bandEnergy.size(); ++band)
            bandEnergy[band] += energyCoefficient
                                * (energy[band] * channelScale - bandEnergy[band]);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAdaptiveEQAudioProcessor::createEditor()
{
    return new MyFirstAdaptiveEQAudioProcessorEditor (*this);
}

bool MyFirstAdaptiveEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAdaptiveEQAudioProcessor::getName() const
{
    return "MyFirstAdaptiveEQ";
}

bool MyFirstAdaptiveEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAdaptiveEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstAdaptiveEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstAdaptiveEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAdaptiveEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAdaptiveEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAdaptiveEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAdaptiveEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAdaptiveEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAdaptiveEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAdaptiveEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAdaptiveEQAudioProcessor();
}
