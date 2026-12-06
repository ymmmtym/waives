#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // The second argument is the host's maximum string length; unused here.
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    juce::String bandName (std::size_t band)
    {
        const auto frequency = MyFirstGraphicEQAudioProcessor::bandFrequencies[band];

        if (frequency >= 1000.0f)
            return juce::String (frequency / 1000.0f, 0) + " kHz";

        return juce::String (frequency, frequency < 100.0f ? 1 : 0) + " Hz";
    }

    // One octave between centres, so a Q near 1.41 gives the familiar graphic
    // EQ shape: adjacent bands overlap without turning a +12 dB boost into a
    // +20 dB peak.
    constexpr double bandQ = 1.41;

    // Recomputing ten bells every 32 samples keeps a dragged slider smooth
    // without running trig on every sample.
    constexpr int coefficientInterval = 32;

    constexpr float flatThresholdDb = 1.0e-4f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGraphicEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    for (std::size_t band = 0; band < numBands; ++band)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::bands[band], versionHint }, bandName (band),
            juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));
    }

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstGraphicEQAudioProcessor::MyFirstGraphicEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    for (std::size_t band = 0; band < numBands; ++band)
        bandParameters[band] = apvts.getRawParameterValue (ParamIDs::bands[band]);

    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstGraphicEQAudioProcessor::~MyFirstGraphicEQAudioProcessor() = default;

//==============================================================================
void MyFirstGraphicEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (std::size_t band = 0; band < numBands; ++band)
    {
        smoothedBands[band].reset (sampleRate, 0.02);
        smoothedBands[band].setCurrentAndTargetValue (bandParameters[band]->load());

        bandIsFlat[band] = true;

        for (auto& filter : filters[band])
            filter.reset();

        applyBandCoefficients (band, smoothedBands[band].getCurrentValue());
    }

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstGraphicEQAudioProcessor::releaseResources()
{
}

bool MyFirstGraphicEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstGraphicEQAudioProcessor::applyBandCoefficients (std::size_t band, float gainDb) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // The RBJ bell is only identity up to rounding, and FMA makes that rounding
    // audible to a bit-exact test. Swap in the exact identity at 0 dB.
    const auto flat = std::abs (gainDb) < flatThresholdDb;
    const auto coefficients = flat
                                  ? waives::dsp::identity()
                                  : waives::dsp::bell (sampleRate, (double) bandFrequencies[band],
                                                       (double) gainDb, bandQ);

    const auto becameFlat = flat && ! bandIsFlat[band];
    bandIsFlat[band] = flat;

    for (auto& filter : filters[band])
    {
        filter.setCoefficients (coefficients);

        // Carrying the old band's ringing into the identity coefficients would
        // leak a tail into an otherwise untouched signal.
        if (becameFlat)
            filter.reset();
    }
}

//==============================================================================
void MyFirstGraphicEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstGraphicEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    // The repo rule is a 20 ms crossfade to the latency-aligned dry, not an
    // immediate switch; these filters add no latency, so the dry is the input.
    processInternal (buffer, true);
}

void MyFirstGraphicEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    for (std::size_t band = 0; band < numBands; ++band)
        smoothedBands[band].setTargetValue (bandParameters[band]->load());

    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, 2);

    std::array<float, numBands> bandGains {};

    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (std::size_t band = 0; band < numBands; ++band)
            bandGains[band] = smoothedBands[band].getNextValue();

        if (sample % coefficientInterval == 0)
            for (std::size_t band = 0; band < numBands; ++band)
                applyBandCoefficients (band, bandGains[band]);

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            auto filtered = dry;

            for (std::size_t band = 0; band < numBands; ++band)
                filtered = filters[band][(std::size_t) channel].processSample (filtered);

            const auto processed = filtered * outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGraphicEQAudioProcessor::createEditor()
{
    return new MyFirstGraphicEQAudioProcessorEditor (*this);
}

bool MyFirstGraphicEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGraphicEQAudioProcessor::getName() const
{
    return "MyFirstGraphicEQ";
}

bool MyFirstGraphicEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGraphicEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstGraphicEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstGraphicEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstGraphicEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGraphicEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGraphicEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGraphicEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGraphicEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGraphicEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGraphicEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGraphicEQAudioProcessor();
}
