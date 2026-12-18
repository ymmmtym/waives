#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatTilt (float dbPerOctave, int)
    {
        return juce::String (dbPerOctave, 1) + " dB/oct";
    }

    juce::String formatRange (float decibels, int) { return juce::String (decibels, 0) + " dB"; }

    juce::String formatSpeed (float columnsPerSecond, int)
    {
        return juce::String (columnsPerSecond, 0) + " /s";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectrogramAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tilt, versionHint }, "Tilt",
        juce::NormalisableRange<float> { 0.0f, 9.0f, 0.1f }, 4.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatTilt)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 30.0f, 96.0f, 1.0f }, 72.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRange)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::speed, versionHint }, "Speed",
        juce::NormalisableRange<float> { 4.0f, 60.0f, 1.0f }, 24.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatSpeed)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::freeze, versionHint }, "Freeze", false));

    return layout;
}

MyFirstSpectrogramAudioProcessor::MyFirstSpectrogramAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    tiltParameter   = apvts.getRawParameterValue (ParamIDs::tilt);
    rangeParameter  = apvts.getRawParameterValue (ParamIDs::range);
    speedParameter  = apvts.getRawParameterValue (ParamIDs::speed);
    freezeParameter = apvts.getRawParameterValue (ParamIDs::freeze);
}

MyFirstSpectrogramAudioProcessor::~MyFirstSpectrogramAudioProcessor() = default;

//==============================================================================
void MyFirstSpectrogramAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    analyzer.reset();
}

void MyFirstSpectrogramAudioProcessor::releaseResources()
{
}

bool MyFirstSpectrogramAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

bool MyFirstSpectrogramAudioProcessor::pullFrame (
        std::array<float, waives::spectrogram::numBins>& binsDb)
{
    std::array<float, waives::spectrogram::numBins> raw {};

    if (! analyzer.pullFrame (raw))
        return false;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto tilt = (double) tiltParameter->load();

    for (int bin = 0; bin < waives::spectrogram::numBins; ++bin)
    {
        const auto frequency = juce::jmax (20.0, (double) bin * sampleRate
                                                     / (double) waives::spectrogram::fftSize);

        // Tilt everything around 1 kHz so broadband material fills the picture
        // evenly instead of fading out towards the top; 0 dB/oct leaves the
        // measured spectrum alone.
        const auto tiltDb = tilt * std::log2 (frequency / 1000.0);

        binsDb[(size_t) bin] = raw[(size_t) bin] + (float) tiltDb;
    }

    return true;
}

//==============================================================================
void MyFirstSpectrogramAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    analyzer.push (buffer, 0, buffer.getNumSamples(), buffer.getNumChannels());
}

void MyFirstSpectrogramAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    analyzer.push (buffer, 0, buffer.getNumSamples(), buffer.getNumChannels());
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectrogramAudioProcessor::createEditor()
{
    return new MyFirstSpectrogramAudioProcessorEditor (*this);
}

bool MyFirstSpectrogramAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectrogramAudioProcessor::getName() const
{
    return "MyFirstSpectrogram";
}

bool MyFirstSpectrogramAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectrogramAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectrogramAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectrogramAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectrogramAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectrogramAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectrogramAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectrogramAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectrogramAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectrogramAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectrogramAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectrogramAudioProcessor();
}
