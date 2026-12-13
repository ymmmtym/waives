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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatSeconds (float seconds, int) { return juce::String (seconds, 1) + " s"; }
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }
    juce::String formatQ (float q, int) { return juce::String (q, 1); }

    constexpr int versionHint = 1;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFeedbackSuppressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, versionHint }, "Sensitivity",
        juce::NormalisableRange<float> { 6.0f, 30.0f, 0.1f }, 15.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        makeLogRange (4.0f, 40.0f, 12.0f), 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Q")
            .withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hold, versionHint }, "Hold",
        makeLogRange (0.1f, 10.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::notches, versionHint }, "Notches",
        juce::StringArray { "4", "8", "12" }, 1));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFeedbackSuppressorAudioProcessor::MyFirstFeedbackSuppressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
    depthParameter       = apvts.getRawParameterValue (ParamIDs::depth);
    widthParameter       = apvts.getRawParameterValue (ParamIDs::width);
    holdParameter        = apvts.getRawParameterValue (ParamIDs::hold);
    notchesParameter     = apvts.getRawParameterValue (ParamIDs::notches);
    bypassParameter      = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFeedbackSuppressorAudioProcessor::~MyFirstFeedbackSuppressorAudioProcessor() = default;

//==============================================================================
void MyFirstFeedbackSuppressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    suppressor.prepare (sampleRate);
}

void MyFirstFeedbackSuppressorAudioProcessor::releaseResources()
{
    suppressor.reset();
}

bool MyFirstFeedbackSuppressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFeedbackSuppressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFeedbackSuppressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFeedbackSuppressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                               bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    if (forceBypass || bypassParameter->load() > 0.5f)
    {
        // No latency and no processing: drop the notches so re-enabling starts
        // from a clean detector instead of stale howls.
        suppressor.reset();
        return;
    }

    // The choice index maps straight to 4 / 8 / 12.
    suppressor.setMaxNotches (4 * (1 + juce::jlimit (0, 2, (int) std::lround (notchesParameter->load()))));
    suppressor.setQ (widthParameter->load());
    suppressor.setDepth (depthParameter->load() * 0.01f);
    suppressor.setHoldSeconds (holdParameter->load());
    suppressor.setSensitivityDb (sensitivityParameter->load());

    suppressor.processBlock (buffer, numSamples);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFeedbackSuppressorAudioProcessor::createEditor()
{
    return new MyFirstFeedbackSuppressorAudioProcessorEditor (*this);
}

bool MyFirstFeedbackSuppressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFeedbackSuppressorAudioProcessor::getName() const
{
    return "MyFirstFeedbackSuppressor";
}

bool MyFirstFeedbackSuppressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFeedbackSuppressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstFeedbackSuppressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFeedbackSuppressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstFeedbackSuppressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFeedbackSuppressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFeedbackSuppressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFeedbackSuppressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFeedbackSuppressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFeedbackSuppressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFeedbackSuppressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFeedbackSuppressorAudioProcessor();
}
