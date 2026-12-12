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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    juce::String formatTrigger (float value, int)
    {
        return (value >= 0.0f ? "+" : "") + juce::String (value, 2);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstOscilloscopeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::timebase, 1 }, "Timebase",
        makeLogRange (1.0f, 100.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::trigger, 1 }, "Trigger",
        juce::NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatTrigger)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::channel, 1 }, "Channel",
        juce::StringArray { "Stereo", "Left", "Right", "Mid" }, 0));

    return layout;
}

MyFirstOscilloscopeAudioProcessor::MyFirstOscilloscopeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timebaseParameter = apvts.getRawParameterValue (ParamIDs::timebase);
    triggerParameter  = apvts.getRawParameterValue (ParamIDs::trigger);
}

MyFirstOscilloscopeAudioProcessor::~MyFirstOscilloscopeAudioProcessor() = default;

//==============================================================================
void MyFirstOscilloscopeAudioProcessor::prepareToPlay (double, int)
{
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

//==============================================================================
void MyFirstOscilloscopeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    capture (buffer);
}

void MyFirstOscilloscopeAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    // A scope keeps watching while the host bypasses it; the audio is never
    // modified either way.
    capture (buffer);
}

void MyFirstOscilloscopeAudioProcessor::capture (const juce::AudioBuffer<float>& buffer) noexcept
{
    scope.push (buffer, 0, buffer.getNumSamples());
}

int MyFirstOscilloscopeAudioProcessor::updateDisplay() noexcept
{
    const auto sampleRate = getSampleRate();

    if (sampleRate <= 0.0)
    {
        scope.pull (0, 0.0f);
        return 0;
    }

    const auto milliseconds = (double) timebaseParameter->load();
    const auto frames = (int) std::round (sampleRate * milliseconds * 0.001);

    return scope.pull (frames, triggerParameter->load());
}

int MyFirstOscilloscopeAudioProcessor::pullDisplay (int numFrames, float triggerLevel) noexcept
{
    return scope.pull (numFrames, triggerLevel);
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
