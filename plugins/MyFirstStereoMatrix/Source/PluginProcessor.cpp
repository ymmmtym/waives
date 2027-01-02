#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Anything at or below this reads as "this path is off". It is the bottom of
    // the range, and mapping it to an exact 0 keeps a default session a true
    // pass-through instead of a -60 dB leak.
    constexpr float offThresholdDb = -59.99f;

    float gainForDb (float db) noexcept
    {
        return db <= offThresholdDb ? 0.0f : juce::Decibels::decibelsToGain (db);
    }

    juce::String formatDecibels (float db, int)
    {
        if (db <= offThresholdDb)
            return "Off";

        return juce::String (db, 2) + " dB";
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so the parser has to accept the "Off" label it prints.
    float parseDecibels (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.equalsIgnoreCase ("off") || trimmed.isEmpty())
            return offThresholdDb - 0.01f;

        if (trimmed.endsWithIgnoreCase ("dB"))
            return trimmed.dropLastCharacters (2).trim().getFloatValue();

        return trimmed.getFloatValue();
    }

    juce::NormalisableRange<float> makeGainRange()
    {
        return { -60.0f, 6.0f, 0.01f };
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstStereoMatrixAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto addGain = [&layout] (const char* id, const char* name, float defaultValue)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name, makeGainRange(), defaultValue,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)
                .withValueFromStringFunction (parseDecibels)));
    };

    addGain (ParamIDs::leftToLeft,   "Left to Left",   0.0f);
    addGain (ParamIDs::leftToRight,  "Left to Right",  -60.0f);
    addGain (ParamIDs::rightToLeft,  "Right to Left",  -60.0f);
    addGain (ParamIDs::rightToRight, "Right to Right", 0.0f);

    const auto addInvert = [&layout] (const char* id, const char* name)
    {
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { id, versionHint }, name, false));
    };

    addInvert (ParamIDs::invertLeftToLeft,   "Invert Left to Left");
    addInvert (ParamIDs::invertLeftToRight,  "Invert Left to Right");
    addInvert (ParamIDs::invertRightToLeft,  "Invert Right to Left");
    addInvert (ParamIDs::invertRightToRight, "Invert Right to Right");

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstStereoMatrixAudioProcessor::MyFirstStereoMatrixAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    leftToLeftParameter   = apvts.getRawParameterValue (ParamIDs::leftToLeft);
    leftToRightParameter  = apvts.getRawParameterValue (ParamIDs::leftToRight);
    rightToLeftParameter  = apvts.getRawParameterValue (ParamIDs::rightToLeft);
    rightToRightParameter = apvts.getRawParameterValue (ParamIDs::rightToRight);
    invertLeftToLeftParameter   = apvts.getRawParameterValue (ParamIDs::invertLeftToLeft);
    invertLeftToRightParameter  = apvts.getRawParameterValue (ParamIDs::invertLeftToRight);
    invertRightToLeftParameter  = apvts.getRawParameterValue (ParamIDs::invertRightToLeft);
    invertRightToRightParameter = apvts.getRawParameterValue (ParamIDs::invertRightToRight);
    bypassParameter       = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstStereoMatrixAudioProcessor::~MyFirstStereoMatrixAudioProcessor() = default;

//==============================================================================
void MyFirstStereoMatrixAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto cell = [this, sampleRate] (juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>& gain,
                                          std::atomic<float>* gainDb, std::atomic<float>* invert)
    {
        gain.reset (sampleRate, 0.02);
        gain.setCurrentAndTargetValue (cellGain (gainDb, invert));
    };

    cell (smoothedLeftToLeft,   leftToLeftParameter,   invertLeftToLeftParameter);
    cell (smoothedLeftToRight,  leftToRightParameter,  invertLeftToRightParameter);
    cell (smoothedRightToLeft,  rightToLeftParameter,  invertRightToLeftParameter);
    cell (smoothedRightToRight, rightToRightParameter, invertRightToRightParameter);

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstStereoMatrixAudioProcessor::releaseResources()
{
}

bool MyFirstStereoMatrixAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

float MyFirstStereoMatrixAudioProcessor::cellGain (std::atomic<float>* gainDb,
                                                   std::atomic<float>* invert) const noexcept
{
    const auto gain = gainForDb (gainDb->load());

    return invert->load() > 0.5f ? -gain : gain;
}

//==============================================================================
void MyFirstStereoMatrixAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstStereoMatrixAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstStereoMatrixAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedLeftToLeft.setTargetValue   (cellGain (leftToLeftParameter,   invertLeftToLeftParameter));
    smoothedLeftToRight.setTargetValue  (cellGain (leftToRightParameter,  invertLeftToRightParameter));
    smoothedRightToLeft.setTargetValue  (cellGain (rightToLeftParameter,  invertRightToLeftParameter));
    smoothedRightToRight.setTargetValue (cellGain (rightToRightParameter, invertRightToRightParameter));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // A mono buffer has no second input, so only the left-to-left path exists;
    // the cross terms would read a channel that is not there.
    const auto stereo = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto leftToLeft   = smoothedLeftToLeft.getNextValue();
        const auto leftToRight  = smoothedLeftToRight.getNextValue();
        const auto rightToLeft  = smoothedRightToLeft.getNextValue();
        const auto rightToRight = smoothedRightToRight.getNextValue();
        const auto wet          = smoothedWet.getNextValue();

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = stereo ? buffer.getSample (1, sample) : dryLeft;

        const auto matrixLeft  = leftToLeft * dryLeft + (stereo ? rightToLeft * dryRight : 0.0f);
        const auto matrixRight = leftToRight * dryLeft + rightToRight * dryRight;

        buffer.setSample (0, sample, dryLeft + wet * (matrixLeft - dryLeft));

        if (stereo)
            buffer.setSample (1, sample, dryRight + wet * (matrixRight - dryRight));
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstStereoMatrixAudioProcessor::createEditor()
{
    return new MyFirstStereoMatrixAudioProcessorEditor (*this);
}

bool MyFirstStereoMatrixAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstStereoMatrixAudioProcessor::getName() const
{
    return "MyFirstStereoMatrix";
}

bool MyFirstStereoMatrixAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstStereoMatrixAudioProcessor::producesMidi() const { return false; }
bool MyFirstStereoMatrixAudioProcessor::isMidiEffect() const { return false; }
double MyFirstStereoMatrixAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstStereoMatrixAudioProcessor::getNumPrograms() { return 1; }
int MyFirstStereoMatrixAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstStereoMatrixAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstStereoMatrixAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstStereoMatrixAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstStereoMatrixAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstStereoMatrixAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstStereoMatrixAudioProcessor();
}
