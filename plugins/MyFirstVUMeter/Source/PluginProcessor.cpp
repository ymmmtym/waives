#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "WaivesDsp.h"

#include <cmath>

namespace
{
    // A VU meter integrates over roughly this long, so short peaks read low
    // and the needle settles instead of jumping with every block.
    constexpr double integrationSeconds = 0.3;

    float toVu (double meanSquare, float calibrationDb) noexcept
    {
        const auto rms = std::sqrt (juce::jmax (0.0, meanSquare));

        if (rms < 1.0e-6)
            return -60.0f;

        const auto decibels = 20.0 * std::log10 (rms) - (double) calibrationDb;

        return (float) juce::jlimit (-60.0, 6.0, decibels);
    }

    float toPeakDb (float peak) noexcept
    {
        return peak < 1.0e-6f ? -120.0f
                              : (float) (20.0 * std::log10 ((double) peak));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVUMeterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::calibration, 1 }, "Calibration",
        juce::NormalisableRange<float> (-30.0f, -6.0f, 0.1f), -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dBFS")));

    return layout;
}

MyFirstVUMeterAudioProcessor::MyFirstVUMeterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    calibrationParameter = apvts.getRawParameterValue (ParamIDs::calibration);
}

MyFirstVUMeterAudioProcessor::~MyFirstVUMeterAudioProcessor() = default;

//==============================================================================
void MyFirstVUMeterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothingCoefficient = std::exp (-1.0 / (integrationSeconds * juce::jmax (1.0, sampleRate)));

    for (int channel = 0; channel < 2; ++channel)
    {
        meanSquare[channel] = 0.0f;
        vuLevel[channel].store (-60.0f, std::memory_order_relaxed);
        peakHold[channel].store (0.0f, std::memory_order_relaxed);
    }
}

void MyFirstVUMeterAudioProcessor::releaseResources()
{
}

bool MyFirstVUMeterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstVUMeterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    measure (buffer);
}

void MyFirstVUMeterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    // A meter keeps reading while the host bypasses the plugin; the audio is
    // never modified either way.
    measure (buffer);
}

void MyFirstVUMeterAudioProcessor::measure (const juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0 || smoothingCoefficient <= 0.0)
        return;

    const auto calibrationDb = getCalibrationDb();

    float channelPeak[2] { 0.0f, 0.0f };

    for (int channel = 0; channel < numChannels; ++channel)
    {
        const auto* samples = buffer.getReadPointer (channel);
        auto energy = meanSquare[channel];
        auto peak = channelPeak[channel];

        for (int sample = 0; sample < numSamples; ++sample)
        {
            const auto value = samples[sample];

            energy = (float) (smoothingCoefficient * (double) energy
                              + (1.0 - smoothingCoefficient) * (double) value * (double) value);

            const auto magnitude = std::abs (value);

            if (magnitude > peak)
                peak = magnitude;
        }

        meanSquare[channel] = energy;
        channelPeak[channel] = peak;
        vuLevel[channel].store (toVu (energy, calibrationDb), std::memory_order_relaxed);
    }

    // A mono track drives both meters, so the second row is not stuck at -inf.
    if (numChannels == 1)
    {
        channelPeak[1] = channelPeak[0];
        vuLevel[1].store (vuLevel[0].load (std::memory_order_relaxed), std::memory_order_relaxed);
    }

    for (int channel = 0; channel < 2; ++channel)
        waives::dsp::updatePeak (peakHold[channel], channelPeak[channel]);
}

//==============================================================================
float MyFirstVUMeterAudioProcessor::getVuLevel (int channel) const noexcept
{
    return vuLevel[juce::jlimit (0, 1, channel)].load (std::memory_order_relaxed);
}

float MyFirstVUMeterAudioProcessor::readPeakDb (int channel) noexcept
{
    return toPeakDb (peakHold[juce::jlimit (0, 1, channel)].exchange (0.0f, std::memory_order_relaxed));
}

float MyFirstVUMeterAudioProcessor::getCalibrationDb() const noexcept
{
    return calibrationParameter != nullptr ? calibrationParameter->load (std::memory_order_relaxed)
                                           : -18.0f;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVUMeterAudioProcessor::createEditor()
{
    return new MyFirstVUMeterAudioProcessorEditor (*this);
}

bool MyFirstVUMeterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVUMeterAudioProcessor::getName() const
{
    return "MyFirstVUMeter";
}

bool MyFirstVUMeterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVUMeterAudioProcessor::producesMidi() const { return false; }
bool MyFirstVUMeterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstVUMeterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstVUMeterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVUMeterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVUMeterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVUMeterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVUMeterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVUMeterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVUMeterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVUMeterAudioProcessor();
}
