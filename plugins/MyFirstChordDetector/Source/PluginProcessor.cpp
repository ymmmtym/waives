#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstChordDetectorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { 30.0f, 95.0f, 1.0f }, 60.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstChordDetectorAudioProcessor::MyFirstChordDetectorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstChordDetectorAudioProcessor::~MyFirstChordDetectorAudioProcessor() = default;

//==============================================================================
void MyFirstChordDetectorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    detector.reset();
    smoothedChroma.fill (0.0f);
    lastChroma.fill (0.0f);
    chord = {};
}

void MyFirstChordDetectorAudioProcessor::releaseResources()
{
}

bool MyFirstChordDetectorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstChordDetectorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // Passes audio through untouched; only the analysis sees it. A bypassed
    // detector stops updating instead of freezing on stale audio.
    if (bypassParameter->load() < 0.5f)
        detector.push (buffer, 0, numSamples, numChannels);
}

//==============================================================================
bool MyFirstChordDetectorAudioProcessor::pullAnalysis()
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    std::array<float, waives::chord::numPitchClasses> chroma {};

    if (! detector.analyse (chroma, sampleRate))
        return false;

    // The chroma of a strummed chord settles over a few frames, so a short
    // average keeps the readout from flickering between relative minors.
    constexpr float smoothing = 0.35f;

    for (size_t index = 0; index < chroma.size(); ++index)
        smoothedChroma[index] = smoothing * smoothedChroma[index]
                                + (1.0f - smoothing) * chroma[index];

    lastChroma = smoothedChroma;
    chord = waives::chord::detect (smoothedChroma, sensitivityParameter->load() * 0.01f);

    return true;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstChordDetectorAudioProcessor::createEditor()
{
    return new MyFirstChordDetectorAudioProcessorEditor (*this);
}

bool MyFirstChordDetectorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstChordDetectorAudioProcessor::getName() const
{
    return "MyFirstChordDetector";
}

bool MyFirstChordDetectorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstChordDetectorAudioProcessor::producesMidi() const { return false; }
bool MyFirstChordDetectorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstChordDetectorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstChordDetectorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstChordDetectorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstChordDetectorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstChordDetectorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstChordDetectorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstChordDetectorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstChordDetectorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstChordDetectorAudioProcessor();
}
