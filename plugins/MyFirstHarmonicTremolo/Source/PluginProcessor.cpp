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
    juce::String formatHertz (float hertz, int decimals)
    {
        return juce::String (hertz, decimals) + " Hz";
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDegrees (float degrees, int) { return juce::String (degrees, 0) + "\u00b0"; }

    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }

    constexpr int retuneInterval = 64;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstHarmonicTremoloAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.1f, 20.0f, 4.0f), 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int) { return formatHertz (value, 2); })
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crossover, versionHint }, "Crossover",
        makeLogRange (100.0f, 2000.0f, 700.0f), 700.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int) { return formatHertz (value, 1); })
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::stereo, versionHint }, "Stereo",
        juce::NormalisableRange<float> { 0.0f, 180.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDegrees)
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

MyFirstHarmonicTremoloAudioProcessor::MyFirstHarmonicTremoloAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter      = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter     = apvts.getRawParameterValue (ParamIDs::depth);
    crossoverParameter = apvts.getRawParameterValue (ParamIDs::crossover);
    stereoParameter    = apvts.getRawParameterValue (ParamIDs::stereo);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstHarmonicTremoloAudioProcessor::~MyFirstHarmonicTremoloAudioProcessor() = default;

//==============================================================================
void MyFirstHarmonicTremoloAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedPhaseOffset.reset (sampleRate, rampSeconds);
    smoothedCrossover.reset (sampleRate, rampSeconds);

    smoothedDepth.setCurrentAndTargetValue (depthParameter->load() * 0.01f);
    smoothedPhaseOffset.setCurrentAndTargetValue (juce::degreesToRadians (stereoParameter->load()));
    smoothedCrossover.setCurrentAndTargetValue (crossoverParameter->load());

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& channel : bandFilters)
        for (auto& filter : channel)
            filter.reset();

    lfoPhase = 0.0;
    currentLowGain.store (1.0f, std::memory_order_relaxed);
    currentHighGain.store (1.0f, std::memory_order_relaxed);
}

void MyFirstHarmonicTremoloAudioProcessor::releaseResources()
{
}

bool MyFirstHarmonicTremoloAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstHarmonicTremoloAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstHarmonicTremoloAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstHarmonicTremoloAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto rateHz = juce::jmax (0.01f, rateParameter->load());
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedDepth.setTargetValue (depthParameter->load() * 0.01f);
    smoothedPhaseOffset.setTargetValue (juce::degreesToRadians (stereoParameter->load()));
    smoothedCrossover.setTargetValue (crossoverParameter->load());
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto phaseIncrement = (double) rateHz / sampleRate;
    constexpr auto butterworthQ = 0.7071067811865476;

    int retuneCountdown = 0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto depth = smoothedDepth.getNextValue();
        const auto phaseOffset = smoothedPhaseOffset.getNextValue();
        const auto wet = smoothedWet.getNextValue();
        const auto crossover = smoothedCrossover.getNextValue();

        if (retuneCountdown <= 0)
        {
            const auto lowCoefficients = waives::dsp::lowPass (sampleRate, crossover, butterworthQ);
            const auto highCoefficients = waives::dsp::highPass (sampleRate, crossover, butterworthQ);

            for (auto& channel : bandFilters)
            {
                channel[0].setCoefficients (lowCoefficients);
                channel[1].setCoefficients (highCoefficients);
            }

            retuneCountdown = retuneInterval;
        }

        --retuneCountdown;

        // At zero depth the band sum is not bit-identical to the input, so the
        // wet path switches to the input itself. The filters still run to keep
        // their state warm for when the depth rises again.
        const auto bandsAreIdentity = depth <= 0.0f;

        float lowGain = 1.0f;
        float highGain = 1.0f;

        for (int channel = 0; channel < juce::jmin (numChannels, 2); ++channel)
        {
            const auto phase = lfoPhase + (channel == 1 ? phaseOffset / juce::MathConstants<double>::twoPi
                                                        : 0.0);
            const auto wrapped = phase - std::floor (phase);

            // Unipolar sine: 1 at the top of the cycle, 0 at the bottom.
            const auto lfo = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * wrapped);

            lowGain  = 1.0f - depth * (float) lfo;
            highGain = 1.0f - depth * (float) (1.0 - lfo);

            const auto input = buffer.getSample (channel, sample);

            const auto low = bandFilters[(size_t) channel][0].processSample (input);
            const auto high = bandFilters[(size_t) channel][1].processSample (input);

            const auto processed = bandsAreIdentity ? input
                                                    : low * lowGain + high * highGain;

            // Exact endpoints keep the 0 % / 100 % / unity paths bit-transparent.
            const auto output = wet >= 1.0f ? processed
                              : wet <= 0.0f ? input
                                            : input + wet * (processed - input);

            buffer.setSample (channel, sample, output);
        }

        currentLowGain.store (lowGain, std::memory_order_relaxed);
        currentHighGain.store (highGain, std::memory_order_relaxed);

        lfoPhase += phaseIncrement;

        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstHarmonicTremoloAudioProcessor::createEditor()
{
    return new MyFirstHarmonicTremoloAudioProcessorEditor (*this);
}

bool MyFirstHarmonicTremoloAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstHarmonicTremoloAudioProcessor::getName() const
{
    return "MyFirstHarmonicTremolo";
}

bool MyFirstHarmonicTremoloAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstHarmonicTremoloAudioProcessor::producesMidi() const { return false; }
bool MyFirstHarmonicTremoloAudioProcessor::isMidiEffect() const { return false; }
double MyFirstHarmonicTremoloAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstHarmonicTremoloAudioProcessor::getNumPrograms() { return 1; }
int MyFirstHarmonicTremoloAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstHarmonicTremoloAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstHarmonicTremoloAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstHarmonicTremoloAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstHarmonicTremoloAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstHarmonicTremoloAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstHarmonicTremoloAudioProcessor();
}
