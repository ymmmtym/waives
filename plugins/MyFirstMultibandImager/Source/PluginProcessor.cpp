#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    // Plain Hz on purpose: a "2.50 kHz" string would parse back as 2.5 and
    // break the value/text round-trip the CLAP validator checks.
    juce::String formatHertz (float hertz, int)
    {
        return juce::String (juce::roundToInt (hertz)) + " Hz";
    }

    constexpr double rampSeconds = 0.02;

    // Filter coefficients are refreshed in chunks instead of every sample, so a
    // crossover sweep costs a handful of sine calls per block.
    constexpr int coefficientChunk = 32;

    void resetAll (std::array<waives::dsp::Biquad, 2>& filters) noexcept
    {
        for (auto& filter : filters)
            filter.reset();
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandImagerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto widthRange = juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowWidth, versionHint }, "Low Width",
        widthRange, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midWidth, versionHint }, "Mid Width",
        widthRange, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highWidth, versionHint }, "High Width",
        widthRange, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        juce::NormalisableRange<float> { 40.0f, 500.0f, 1.0f, 0.5f }, 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        juce::NormalisableRange<float> { 800.0f, 12000.0f, 1.0f, 0.4f }, 2500.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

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

MyFirstMultibandImagerAudioProcessor::MyFirstMultibandImagerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowWidthParameter      = apvts.getRawParameterValue (ParamIDs::lowWidth);
    midWidthParameter      = apvts.getRawParameterValue (ParamIDs::midWidth);
    highWidthParameter     = apvts.getRawParameterValue (ParamIDs::highWidth);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandImagerAudioProcessor::~MyFirstMultibandImagerAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandImagerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLowWidth.reset (sampleRate, rampSeconds);
    smoothedMidWidth.reset (sampleRate, rampSeconds);
    smoothedHighWidth.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedLowWidth.setCurrentAndTargetValue (lowWidthParameter->load() * 0.01f);
    smoothedMidWidth.setCurrentAndTargetValue (midWidthParameter->load() * 0.01f);
    smoothedHighWidth.setCurrentAndTargetValue (highWidthParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    resetAll (lowBandFilters);
    resetAll (lowBandHighFilters);
    resetAll (midBandFilters);
    resetAll (highBandFilters);
    lowAlignFilter.reset();

    lastLowCrossover  = -1000.0f;
    lastHighCrossover = -1000.0f;
    updateCrossoverCoefficients (sampleRate);
}

void MyFirstMultibandImagerAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandImagerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstMultibandImagerAudioProcessor::updateCrossoverCoefficients (double sampleRate) noexcept
{
    const auto lowHz = lowCrossoverParameter->load();
    auto highHz      = highCrossoverParameter->load();

    // The parameters cannot cross, but a restored state or a host automation
    // jump could still hand us a high corner below the low one.
    highHz = std::max (highHz, lowHz * 2.0f);

    if (std::abs (lowHz - lastLowCrossover) > 0.01f)
    {
        const auto low  = waives::dsp::lowPass (sampleRate, lowHz, 0.7071);
        const auto high = waives::dsp::highPass (sampleRate, lowHz, 0.7071);

        for (auto& filter : lowBandFilters)
            filter.setCoefficients (low);

        for (auto& filter : lowBandHighFilters)
            filter.setCoefficients (high);

        lastLowCrossover = lowHz;
    }

    if (std::abs (highHz - lastHighCrossover) > 0.01f)
    {
        const auto low  = waives::dsp::lowPass (sampleRate, highHz, 0.7071);
        const auto high = waives::dsp::highPass (sampleRate, highHz, 0.7071);

        for (auto& filter : midBandFilters)
            filter.setCoefficients (low);

        for (auto& filter : highBandFilters)
            filter.setCoefficients (high);

        lowAlignFilter.setCoefficients (waives::dsp::allPass (sampleRate, highHz, 0.7071));

        lastHighCrossover = highHz;
    }
}

//==============================================================================
void MyFirstMultibandImagerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandImagerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandImagerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                            bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    smoothedLowWidth.setTargetValue (lowWidthParameter->load() * 0.01f);
    smoothedMidWidth.setTargetValue (midWidthParameter->load() * 0.01f);
    smoothedHighWidth.setTargetValue (highWidthParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto stereo = numChannels >= 2;

    auto* left  = buffer.getWritePointer (0);
    auto* right = stereo ? buffer.getWritePointer (1) : nullptr;

    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += coefficientChunk)
    {
        const auto chunkLength = juce::jmin (coefficientChunk, numSamples - chunkStart);

        updateCrossoverCoefficients (sampleRate);

        for (int offset = 0; offset < chunkLength; ++offset)
        {
            const auto sample = chunkStart + offset;

            const auto lowWidth  = smoothedLowWidth.getNextValue();
            const auto midWidth  = smoothedMidWidth.getNextValue();
            const auto highWidth = smoothedHighWidth.getNextValue();
            const auto outputGain = smoothedOutputGain.getNextValue();
            const auto wet        = smoothedWet.getNextValue();

            const auto dryLeft = left[sample];

            if (! stereo)
            {
                // Width needs a side signal, so mono only gets output and mix.
                const auto wetSample = dryLeft * outputGain;
                left[sample] = wetSample * wet + dryLeft * (1.0f - wet);
                continue;
            }

            const auto dryRight = right[sample];

            const auto midSignal = (dryLeft + dryRight) * 0.5f;
            auto side = (dryLeft - dryRight) * 0.5f;

            // Linkwitz-Riley 4th-order split of the side signal.
            auto low = lowBandFilters[0].processSample (side);
            low = lowBandFilters[1].processSample (low);
            low = lowAlignFilter.processSample (low);

            auto rest = lowBandHighFilters[0].processSample (side);
            rest = lowBandHighFilters[1].processSample (rest);

            auto midBand = midBandFilters[0].processSample (rest);
            midBand = midBandFilters[1].processSample (midBand);

            auto highBand = highBandFilters[0].processSample (rest);
            highBand = highBandFilters[1].processSample (highBand);

            // Width 1 is an exact pass-through of its band, so the neutral
            // setting is transparent.
            auto shapedSide = low * lowWidth + midBand * midWidth + highBand * highWidth;

            const auto wetLeft  = (midSignal + shapedSide) * outputGain;
            const auto wetRight = (midSignal - shapedSide) * outputGain;

            left[sample]  = wetLeft * wet + dryLeft * (1.0f - wet);
            right[sample] = wetRight * wet + dryRight * (1.0f - wet);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandImagerAudioProcessor::createEditor()
{
    return new MyFirstMultibandImagerAudioProcessorEditor (*this);
}

bool MyFirstMultibandImagerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandImagerAudioProcessor::getName() const
{
    return "MyFirstMultibandImager";
}

bool MyFirstMultibandImagerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandImagerAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandImagerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMultibandImagerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMultibandImagerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandImagerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandImagerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandImagerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandImagerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandImagerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandImagerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandImagerAudioProcessor();
}
