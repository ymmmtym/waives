#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so the parameters format themselves.
    juce::String formatBpm (float value, int) { return juce::String (juce::roundToInt (value)) + " BPM"; }
    juce::String formatPercent (float value, int) { return juce::String (juce::roundToInt (value * 100.0f)) + " %"; }

    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }
    float parsePercent (const juce::String& text)
    {
        return juce::jlimit (0.0f, 1.0f, text.trim().getFloatValue() * 0.01f);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTempoDetectorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::minBpm, 1 }, "Min BPM",
        juce::NormalisableRange<float> { 40.0f, 160.0f, 1.0f }, 60.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatBpm)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::maxBpm, 1 }, "Max BPM",
        juce::NormalisableRange<float> { 80.0f, 240.0f, 1.0f }, 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatBpm)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sensitivity, 1 }, "Sensitivity",
        juce::NormalisableRange<float> { 0.0f, 1.0f, 0.01f }, 0.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    return layout;
}

MyFirstTempoDetectorAudioProcessor::MyFirstTempoDetectorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    minBpmParameter      = apvts.getRawParameterValue (ParamIDs::minBpm);
    maxBpmParameter      = apvts.getRawParameterValue (ParamIDs::maxBpm);
    sensitivityParameter = apvts.getRawParameterValue (ParamIDs::sensitivity);
}

MyFirstTempoDetectorAudioProcessor::~MyFirstTempoDetectorAudioProcessor() = default;

//==============================================================================
void MyFirstTempoDetectorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    detector.prepare (sampleRate, juce::jmax (1, getTotalNumInputChannels()));
    resetRequested.store (false, std::memory_order_relaxed);
}

void MyFirstTempoDetectorAudioProcessor::releaseResources()
{
}

bool MyFirstTempoDetectorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstTempoDetectorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    analyse (buffer);
}

void MyFirstTempoDetectorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    // The plugin never alters the audio, so a host bypass keeps the readout live
    // instead of freezing it at the last value.
    juce::ignoreUnused (midiMessages);
    analyse (buffer);
}

void MyFirstTempoDetectorAudioProcessor::analyse (juce::AudioBuffer<float>& buffer)
{
    if (buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0)
        return;

    if (resetRequested.exchange (false, std::memory_order_relaxed))
        detector.reset();

    detector.setRange (minBpmParameter->load (std::memory_order_relaxed),
                       maxBpmParameter->load (std::memory_order_relaxed));
    detector.setSensitivity (sensitivityParameter->load (std::memory_order_relaxed));

    detector.process (buffer.getArrayOfReadPointers(),
                      buffer.getNumChannels(),
                      buffer.getNumSamples());
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTempoDetectorAudioProcessor::createEditor()
{
    return new MyFirstTempoDetectorAudioProcessorEditor (*this);
}

bool MyFirstTempoDetectorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTempoDetectorAudioProcessor::getName() const
{
    return "MyFirstTempoDetector";
}

bool MyFirstTempoDetectorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTempoDetectorAudioProcessor::producesMidi() const { return false; }
bool MyFirstTempoDetectorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTempoDetectorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTempoDetectorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTempoDetectorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTempoDetectorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTempoDetectorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTempoDetectorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTempoDetectorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTempoDetectorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTempoDetectorAudioProcessor();
}
