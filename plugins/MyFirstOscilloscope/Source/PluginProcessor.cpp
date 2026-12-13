#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatMilliseconds (float ms, int)
    {
        return ms < 10.0f ? juce::String (ms, 2) + " ms" : juce::String (ms, 1) + " ms";
    }

    juce::String formatLevel (float level, int)
    {
        return juce::String (level, 2);
    }

    juce::String formatDecibels (float db, int)
    {
        return juce::String (db, 1) + " dB";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstOscilloscopeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    juce::NormalisableRange<float> timeRange { 0.2f, 100.0f, 0.01f };
    timeRange.setSkewForCentre (10.0f);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::timeMs, versionHint }, "Time",
        timeRange, 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::triggerLevel, versionHint }, "Trigger Level",
        juce::NormalisableRange<float> { -1.0f, 1.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatLevel)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::triggerEdge, versionHint }, "Trigger Edge",
        juce::StringArray { "Rising", "Falling" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::autoTrigger, versionHint }, "Auto Trigger", true));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::displayGain, versionHint }, "Display Gain",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::channel, versionHint }, "Channel",
        juce::StringArray { "Left", "Right", "Mid", "Side" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::freeze, versionHint }, "Freeze", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstOscilloscopeAudioProcessor::MyFirstOscilloscopeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeMsParameter       = apvts.getRawParameterValue (ParamIDs::timeMs);
    triggerLevelParameter = apvts.getRawParameterValue (ParamIDs::triggerLevel);
    triggerEdgeParameter  = apvts.getRawParameterValue (ParamIDs::triggerEdge);
    autoTriggerParameter  = apvts.getRawParameterValue (ParamIDs::autoTrigger);
    displayGainParameter  = apvts.getRawParameterValue (ParamIDs::displayGain);
    channelParameter      = apvts.getRawParameterValue (ParamIDs::channel);
    freezeParameter       = apvts.getRawParameterValue (ParamIDs::freeze);
    bypassParameter       = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstOscilloscopeAudioProcessor::~MyFirstOscilloscopeAudioProcessor() = default;

//==============================================================================
void MyFirstOscilloscopeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    scope.reset();
}

void MyFirstOscilloscopeAudioProcessor::releaseResources()
{
}

bool MyFirstOscilloscopeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

int MyFirstOscilloscopeAudioProcessor::getWindowSamples() const noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto milliseconds = (double) timeMsParameter->load();

    return juce::jlimit (64, waives::scope::maxWindow,
                         (int) std::lround (sampleRate * milliseconds * 0.001));
}

bool MyFirstOscilloscopeAudioProcessor::pullWaveform (float* destination, int& numSamples)
{
    const auto window = getWindowSamples();

    if (! scope.pullWindow (destination, window,
                            triggerLevelParameter->load(),
                            triggerEdgeParameter->load() < 0.5f,
                            autoTriggerParameter->load() > 0.5f))
        return false;

    const auto gain = juce::Decibels::decibelsToGain (displayGainParameter->load());

    for (int i = 0; i < window; ++i)
        destination[i] *= gain;

    numSamples = window;
    return true;
}

//==============================================================================
void MyFirstOscilloscopeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    if (freezeParameter->load() > 0.5f || bypassParameter->load() > 0.5f)
        return;

    const auto mode = (waives::scope::ChannelMode) juce::jlimit (0, 3, (int) channelParameter->load());
    scope.push (buffer, 0, buffer.getNumSamples(), mode);
}

void MyFirstOscilloscopeAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    // No latency and no processing, so the default passthrough is already
    // correct; still feed the scope so the display keeps moving in bypass.
    if (freezeParameter->load() > 0.5f)
        return;

    const auto mode = (waives::scope::ChannelMode) juce::jlimit (0, 3, (int) channelParameter->load());
    scope.push (buffer, 0, buffer.getNumSamples(), mode);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstOscilloscopeAudioProcessor::createEditor()
{
    return new MyFirstOscilloscopeAudioProcessorEditor (*this);
}

bool MyFirstOscilloscopeAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstOscilloscopeAudioProcessor::getName() const
{
    return "MyFirstOscilloscope";
}

bool MyFirstOscilloscopeAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstOscilloscopeAudioProcessor::producesMidi() const { return false; }
bool MyFirstOscilloscopeAudioProcessor::isMidiEffect() const { return false; }
double MyFirstOscilloscopeAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstOscilloscopeAudioProcessor::getNumPrograms() { return 1; }
int MyFirstOscilloscopeAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstOscilloscopeAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstOscilloscopeAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstOscilloscopeAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstOscilloscopeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstOscilloscopeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstOscilloscopeAudioProcessor();
}
