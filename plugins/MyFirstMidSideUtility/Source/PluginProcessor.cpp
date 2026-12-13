#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int)
    {
        auto text = juce::String (db, 1);

        if (db > 0.0f)
            text = "+" + text;

        return text + " dB";
    }

    float parseDecibels (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideUtilityAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mid, versionHint }, "Mid",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    // -60 dB is quiet enough to count as "side removed" for mono checks.
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::side, versionHint }, "Side",
        juce::NormalisableRange<float> { -60.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::solo, versionHint }, "Solo",
        juce::StringArray { "Off", "Mid", "Side" }, soloOff));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMidSideUtilityAudioProcessor::MyFirstMidSideUtilityAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midParameter    = apvts.getRawParameterValue (ParamIDs::mid);
    sideParameter   = apvts.getRawParameterValue (ParamIDs::side);
    soloParameter   = apvts.getRawParameterValue (ParamIDs::solo);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideUtilityAudioProcessor::~MyFirstMidSideUtilityAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideUtilityAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMidGain.reset (sampleRate, smoothingSeconds);
    smoothedSideGain.reset (sampleRate, smoothingSeconds);
    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedMidGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (midParameter->load()));
    smoothedSideGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (sideParameter->load()));
    smoothedOutputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with bypass engaged starts dry, so the first block does
    // not fade down from a fully processed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstMidSideUtilityAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideUtilityAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMidSideUtilityAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideUtilityAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideUtilityAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMidGain.setTargetValue (juce::Decibels::decibelsToGain (midParameter->load()));
    smoothedSideGain.setTargetValue (juce::Decibels::decibelsToGain (sideParameter->load()));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // getRawParameterValue() returns the choice index for a choice parameter.
    const auto soloMode = static_cast<int> (std::lround (soloParameter->load()));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto midGain    = smoothedMidGain.getNextValue();
        const auto sideGain   = smoothedSideGain.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        if (numChannels >= 2)
        {
            const auto left  = buffer.getSample (0, sample);
            const auto right = buffer.getSample (1, sample);

            auto mid  = 0.5f * (left + right);
            auto side = 0.5f * (left - right);

            if (soloMode == soloMid)
                side = 0.0f;
            else if (soloMode == soloSide)
                mid = 0.0f;

            mid  *= midGain;
            side *= sideGain;

            const auto processedLeft  = (mid + side) * outputGain;
            const auto processedRight = (mid - side) * outputGain;

            buffer.setSample (0, sample, left  + wet * (processedLeft  - left));
            buffer.setSample (1, sample, right + wet * (processedRight - right));
        }
        else
        {
            // A mono stream has no side component; the mid gain is just a trim.
            const auto input = buffer.getSample (0, sample);
            const auto mid   = soloMode == soloSide ? 0.0f : input * midGain;
            const auto processed = mid * outputGain;

            buffer.setSample (0, sample, input + wet * (processed - input));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideUtilityAudioProcessor::createEditor()
{
    return new MyFirstMidSideUtilityAudioProcessorEditor (*this);
}

bool MyFirstMidSideUtilityAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideUtilityAudioProcessor::getName() const
{
    return "MyFirstMidSideUtility";
}

bool MyFirstMidSideUtilityAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideUtilityAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideUtilityAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMidSideUtilityAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMidSideUtilityAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideUtilityAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideUtilityAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideUtilityAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideUtilityAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideUtilityAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideUtilityAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideUtilityAudioProcessor();
}
