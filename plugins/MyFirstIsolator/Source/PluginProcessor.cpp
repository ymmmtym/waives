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

    juce::String formatDecibels (float decibels, int)
    {
        return juce::String (decibels, 1) + " dB";
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }

    float numberFromText (const juce::String& text) { return text.getFloatValue(); }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;

    constexpr float mutedGainDb = -60.0f;

    /** The bottom of the gain range is a mute, so a knob slammed to the floor
        kills the band just like the button does. */
    float bandGain (float decibels, bool killed) noexcept
    {
        if (killed || decibels <= mutedGainDb)
            return 0.0f;

        return juce::Decibels::decibelsToGain (decibels);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstIsolatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto gainRange = juce::NormalisableRange<float> { -60.0f, 12.0f, 0.1f };

    const auto gainAttributes = juce::AudioParameterFloatAttributes()
                                    .withLabel ("dB")
                                    .withStringFromValueFunction (formatDecibels)
                                    .withValueFromStringFunction (numberFromText);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowGain, versionHint }, "Low Gain", gainRange, 0.0f,
        gainAttributes));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midGain, versionHint }, "Mid Gain", gainRange, 0.0f,
        gainAttributes));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highGain, versionHint }, "High Gain", gainRange, 0.0f,
        gainAttributes));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::lowKill, versionHint }, "Low Kill", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::midKill, versionHint }, "Mid Kill", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::highKill, versionHint }, "High Kill", false));

    const auto hertzAttributes = juce::AudioParameterFloatAttributes()
                                    .withLabel ("Hz")
                                    .withStringFromValueFunction (formatHertz)
                                    .withValueFromStringFunction (numberFromText);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        makeLogRange (40.0f, 1000.0f, 250.0f), 250.0f, hertzAttributes));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        makeLogRange (800.0f, 16000.0f, 2500.0f), 2500.0f, hertzAttributes));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (numberFromText)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstIsolatorAudioProcessor::MyFirstIsolatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowGainParameter       = apvts.getRawParameterValue (ParamIDs::lowGain);
    midGainParameter       = apvts.getRawParameterValue (ParamIDs::midGain);
    highGainParameter      = apvts.getRawParameterValue (ParamIDs::highGain);
    lowKillParameter       = apvts.getRawParameterValue (ParamIDs::lowKill);
    midKillParameter       = apvts.getRawParameterValue (ParamIDs::midKill);
    highKillParameter      = apvts.getRawParameterValue (ParamIDs::highKill);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstIsolatorAudioProcessor::~MyFirstIsolatorAudioProcessor() = default;

//==============================================================================
void MyFirstIsolatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    smoothedLowGain.reset (sampleRate, smoothingSeconds);
    smoothedMidGain.reset (sampleRate, smoothingSeconds);
    smoothedHighGain.reset (sampleRate, smoothingSeconds);
    smoothedOutput.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedLowGain.setCurrentAndTargetValue (
        bandGain (lowGainParameter->load(), lowKillParameter->load() > 0.5f));
    smoothedMidGain.setCurrentAndTargetValue (
        bandGain (midGainParameter->load(), midKillParameter->load() > 0.5f));
    smoothedHighGain.setCurrentAndTargetValue (
        bandGain (highGainParameter->load(), highKillParameter->load() > 0.5f));
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    splitter.prepare (sampleRate);
    splitter.setCrossovers ((double) lowCrossoverParameter->load(),
                            (double) highCrossoverParameter->load());
}

void MyFirstIsolatorAudioProcessor::releaseResources()
{
}

bool MyFirstIsolatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstIsolatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstIsolatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstIsolatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedLowGain.setTargetValue (
        bandGain (lowGainParameter->load(), lowKillParameter->load() > 0.5f));
    smoothedMidGain.setTargetValue (
        bandGain (midGainParameter->load(), midKillParameter->load() > 0.5f));
    smoothedHighGain.setTargetValue (
        bandGain (highGainParameter->load(), highKillParameter->load() > 0.5f));
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto lowCrossover  = (double) lowCrossoverParameter->load();
    const auto highCrossover = (double) highCrossoverParameter->load();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % retuneInterval == 0)
            splitter.setCrossovers (lowCrossover, highCrossover);

        const auto lowGain  = smoothedLowGain.getNextValue();
        const auto midGain  = smoothedMidGain.getNextValue();
        const auto highGain = smoothedHighGain.getNextValue();
        const auto output   = smoothedOutput.getNextValue();
        const auto wet      = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            float low = 0.0f, mid = 0.0f, high = 0.0f;
            splitter.processSample (channel, dry, low, mid, high);

            const auto processed = (low * lowGain + mid * midGain + high * highGain) * output;

            buffer.setSample (channel, sample, wet * processed + (1.0f - wet) * dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstIsolatorAudioProcessor::createEditor()
{
    return new MyFirstIsolatorAudioProcessorEditor (*this);
}

bool MyFirstIsolatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstIsolatorAudioProcessor::getName() const
{
    return "MyFirstIsolator";
}

bool MyFirstIsolatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstIsolatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstIsolatorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstIsolatorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstIsolatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstIsolatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstIsolatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstIsolatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstIsolatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstIsolatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstIsolatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstIsolatorAudioProcessor();
}
