#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (std::round (percent), 0) + " %"; }

    constexpr float lowShelfHz   = 200.0f;
    constexpr float highShelfHz  = 4000.0f;
    constexpr float lowShelfMax  = 12.0f;   // dB of low boost at -40 dB volume and 100 % amount
    constexpr float highShelfMax = 6.0f;    // dB of high boost in the same condition
    constexpr float fullRangeDb  = 40.0f;
    constexpr int   coefficientChunk = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLoudnessControlAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::volume, versionHint }, "Volume",
        juce::NormalisableRange<float> { -40.0f, 6.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstLoudnessControlAudioProcessor::MyFirstLoudnessControlAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    volumeParameter = apvts.getRawParameterValue (ParamIDs::volume);
    amountParameter = apvts.getRawParameterValue (ParamIDs::amount);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstLoudnessControlAudioProcessor::~MyFirstLoudnessControlAudioProcessor() = default;

//==============================================================================
void MyFirstLoudnessControlAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedVolumeDb.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedVolumeDb.setCurrentAndTargetValue (volumeParameter->load());
    // A session saved with the bypass engaged starts dry, so the first block
    // does not fade down from the processed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    for (auto& filter : lowShelfFilters)
    {
        filter.reset();
        filter.setCoefficients (waives::dsp::identity());
    }

    for (auto& filter : highShelfFilters)
    {
        filter.reset();
        filter.setCoefficients (waives::dsp::identity());
    }

    lastLowGainDb = -1.0f;
    lastHighGainDb = -1.0f;
    updateShelves (smoothedVolumeDb.getCurrentValue(), amountParameter->load());
}

void MyFirstLoudnessControlAudioProcessor::releaseResources()
{
}

bool MyFirstLoudnessControlAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstLoudnessControlAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLoudnessControlAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLoudnessControlAudioProcessor::updateShelves (float volumeDb, float amountPercent) noexcept
{
    const auto ratio = juce::jlimit (0.0f, 1.0f, -volumeDb / fullRangeDb);
    const auto amount = juce::jlimit (0.0f, 1.0f, amountPercent * 0.01f);
    const auto lowGainDb  = lowShelfMax  * amount * ratio;
    const auto highGainDb = highShelfMax * amount * ratio;

    if (std::abs (lowGainDb - lastLowGainDb) < 0.01f
        && std::abs (highGainDb - lastHighGainDb) < 0.01f)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto low = lowGainDb > 0.001f
                         ? waives::dsp::lowShelf (sampleRate, lowShelfHz, lowGainDb)
                         : waives::dsp::identity();
    const auto high = highGainDb > 0.001f
                          ? waives::dsp::highShelf (sampleRate, highShelfHz, highGainDb)
                          : waives::dsp::identity();

    for (auto& filter : lowShelfFilters)
        filter.setCoefficients (low);

    for (auto& filter : highShelfFilters)
        filter.setCoefficients (high);

    // The shelves are not bit-exact at 0 dB, so clear their state when they
    // return to identity. Otherwise the tail of the previous setting leaks
    // into the pass-through.
    if (lowGainDb <= 0.001f && highGainDb <= 0.001f)
    {
        for (auto& filter : lowShelfFilters)
            filter.reset();

        for (auto& filter : highShelfFilters)
            filter.reset();
    }

    lastLowGainDb = lowGainDb;
    lastHighGainDb = highGainDb;
}

void MyFirstLoudnessControlAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                            bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedVolumeDb.setTargetValue (volumeParameter->load());
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto amount = amountParameter->load();

    for (int start = 0; start < numSamples; start += coefficientChunk)
    {
        const auto end = juce::jmin (start + coefficientChunk, numSamples);

        updateShelves (smoothedVolumeDb.getCurrentValue(), amount);

        for (int sample = start; sample < end; ++sample)
        {
            const auto gain = juce::Decibels::decibelsToGain (smoothedVolumeDb.getNextValue());
            const auto wet = smoothedWet.getNextValue();

            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto input = buffer.getSample (channel, sample);
                const auto shaped = highShelfFilters[(size_t) channel].processSample (
                    lowShelfFilters[(size_t) channel].processSample (input));
                const auto processed = gain * shaped;

                buffer.setSample (channel, sample, input + wet * (processed - input));
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLoudnessControlAudioProcessor::createEditor()
{
    return new MyFirstLoudnessControlAudioProcessorEditor (*this);
}

bool MyFirstLoudnessControlAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLoudnessControlAudioProcessor::getName() const
{
    return "MyFirstLoudnessControl";
}

bool MyFirstLoudnessControlAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLoudnessControlAudioProcessor::producesMidi() const { return false; }
bool MyFirstLoudnessControlAudioProcessor::isMidiEffect() const { return false; }
double MyFirstLoudnessControlAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstLoudnessControlAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLoudnessControlAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLoudnessControlAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLoudnessControlAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLoudnessControlAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLoudnessControlAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLoudnessControlAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLoudnessControlAudioProcessor();
}
