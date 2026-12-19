#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "WaivesDsp.h"

#include <cmath>

namespace
{
    // The meter shows -100 dBFS for digital silence instead of -inf so the
    // editor can draw it without a special case.
    constexpr float floorDb = -100.0f;

    float amplitudeToDb (float amplitude) noexcept
    {
        return amplitude > 0.0f ? juce::jmax (floorDb, juce::Decibels::gainToDecibels (amplitude, floorDb))
                                : floorDb;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTruePeakMeterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::reference, versionHint }, "Reference",
        juce::NormalisableRange<float> { -40.0f, 0.0f, 0.1f }, -14.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction ([] (float value, int)
                                          { return juce::String (value, 1) + " dB"; })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::hold, versionHint }, "Hold", true));

    return layout;
}

MyFirstTruePeakMeterAudioProcessor::MyFirstTruePeakMeterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    referenceParameter = apvts.getRawParameterValue (ParamIDs::reference);
    holdParameter      = apvts.getRawParameterValue (ParamIDs::hold);
}

MyFirstTruePeakMeterAudioProcessor::~MyFirstTruePeakMeterAudioProcessor() = default;

//==============================================================================
void MyFirstTruePeakMeterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    for (auto& detector : detectors)
        detector.prepare();

    samplePeak.store (0.0f, std::memory_order_relaxed);
    truePeak.store (0.0f, std::memory_order_relaxed);
}

void MyFirstTruePeakMeterAudioProcessor::releaseResources()
{
}

bool MyFirstTruePeakMeterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTruePeakMeterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTruePeakMeterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    // Nothing is written either way, so bypassed audio is already exact; it
    // just stops the meters instead of leaving a stale peak on screen.
    processInternal (buffer, false);
}

void MyFirstTruePeakMeterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool meter)
{
    const juce::ScopedNoDenormals noDenormals;

    if (! meter || currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    auto blockSamplePeak = 0.0f;
    auto blockTruePeak   = 0.0f;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto& detector = detectors[(size_t) channel];
        const auto* samples = buffer.getReadPointer (channel);

        for (int sample = 0; sample < numSamples; ++sample)
        {
            const auto value = samples[sample];

            blockSamplePeak = juce::jmax (blockSamplePeak, std::abs (value));
            blockTruePeak   = juce::jmax (blockTruePeak, detector.processSample (value));
        }
    }

    // The audio thread only merges; the editor decides whether to latch the
    // value or let it fall, so "Hold" needs no extra state here.
    waives::dsp::updatePeak (samplePeak, blockSamplePeak);
    waives::dsp::updatePeak (truePeak, blockTruePeak);
}

MyFirstTruePeakMeterAudioProcessor::MeterValues
MyFirstTruePeakMeterAudioProcessor::readAndClearPeaks() noexcept
{
    const auto sample = samplePeak.exchange (0.0f, std::memory_order_relaxed);
    const auto truth  = truePeak.exchange (0.0f, std::memory_order_relaxed);

    return { amplitudeToDb (sample), amplitudeToDb (truth) };
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTruePeakMeterAudioProcessor::createEditor()
{
    return new MyFirstTruePeakMeterAudioProcessorEditor (*this);
}

bool MyFirstTruePeakMeterAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstTruePeakMeterAudioProcessor::getName() const
{
    return "MyFirstTruePeakMeter";
}

bool MyFirstTruePeakMeterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTruePeakMeterAudioProcessor::producesMidi() const { return false; }
bool MyFirstTruePeakMeterAudioProcessor::isMidiEffect() const { return false; }

double MyFirstTruePeakMeterAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstTruePeakMeterAudioProcessor::getNumPrograms()             { return 1; }
int MyFirstTruePeakMeterAudioProcessor::getCurrentProgram()           { return 0; }
void MyFirstTruePeakMeterAudioProcessor::setCurrentProgram (int)      {}
const juce::String MyFirstTruePeakMeterAudioProcessor::getProgramName (int) { return {}; }
void MyFirstTruePeakMeterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTruePeakMeterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTruePeakMeterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTruePeakMeterAudioProcessor();
}
