#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatMilliseconds (float value, int) { return juce::String (value, 1) + " ms"; }
    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }

    constexpr double smoothingSeconds = 0.02;

    // Enough for the top of the delay range at any rate the host will use.
    constexpr int maxDelayMilliseconds = 30;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstHaasPannerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::delay, versionHint }, "Delay",
        juce::NormalisableRange<float> { 0.5f, (float) maxDelayMilliseconds, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::side, versionHint }, "Delayed Side",
        juce::StringArray { "Left", "Right" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstHaasPannerAudioProcessor::MyFirstHaasPannerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    delayParameter  = apvts.getRawParameterValue (ParamIDs::delay);
    sideParameter   = apvts.getRawParameterValue (ParamIDs::side);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstHaasPannerAudioProcessor::~MyFirstHaasPannerAudioProcessor() = default;

//==============================================================================
void MyFirstHaasPannerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedDelaySamples.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedSide.reset (sampleRate, smoothingSeconds);

    smoothedDelaySamples.setCurrentAndTargetValue (
        (float) ((double) delayParameter->load() * sampleRate * 0.001));
    smoothedMix.setCurrentAndTargetValue (
        bypassParameter->load() > 0.5f ? 0.0f : mixParameter->load() * 0.01f);
    smoothedSide.setCurrentAndTargetValue (sideParameter->load() > 0.5f ? 1.0f : 0.0f);

    delayLine.prepare (2, juce::jmax (8, (int) std::ceil (sampleRate * 0.001 * maxDelayMilliseconds) + 4));
    delayLine.reset();
}

void MyFirstHaasPannerAudioProcessor::releaseResources()
{
}

bool MyFirstHaasPannerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstHaasPannerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstHaasPannerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstHaasPannerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // The delay length is computed in double: 0.001f is not exact, and the
    // error at 480 samples is enough to move the tap off the impulse peak.
    const auto delaySamples = juce::jlimit (
        1.0f, (float) delayLine.getCapacity() - 3.0f,
        (float) ((double) delayParameter->load() * currentSampleRate.load() * 0.001));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto mix = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedDelaySamples.setTargetValue (delaySamples);
    smoothedMix.setTargetValue (mix);

    // A single-channel buffer cannot carry a precedence cue, and a fully dry
    // mix must stay bit-exact, so both paths only keep the delay line fed.
    if (numChannels < 2 || (smoothedMix.getCurrentValue() <= 0.0f && ! smoothedMix.isSmoothing()))
    {
        auto* left  = buffer.getWritePointer (0);
        auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

        for (int i = 0; i < numSamples; ++i)
        {
            delayLine.write (0, left[i]);
            delayLine.write (1, right != nullptr ? right[i] : 0.0f);
            delayLine.advance();
        }

        return;
    }

    smoothedSide.setTargetValue (sideParameter->load() > 0.5f ? 1.0f : 0.0f);

    auto* left  = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        delayLine.write (0, left[i]);
        delayLine.write (1, right[i]);

        const auto samples = smoothedDelaySamples.getNextValue();
        const auto wet     = smoothedMix.getNextValue();
        const auto side    = smoothedSide.getNextValue();

        // side is 0 while the left channel carries the cue and 1 for the right.
        // Ramping the per-channel amount lets a side change crossfade instead
        // of switching both channels at a block boundary.
        const auto leftWet  = wet * (1.0f - side);
        const auto rightWet = wet * side;

        left[i]  += leftWet  * (delayLine.read (0, samples) - left[i]);
        right[i] += rightWet * (delayLine.read (1, samples) - right[i]);

        delayLine.advance();
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstHaasPannerAudioProcessor::createEditor()
{
    return new MyFirstHaasPannerAudioProcessorEditor (*this);
}

bool MyFirstHaasPannerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstHaasPannerAudioProcessor::getName() const { return "MyFirstHaasPanner"; }

bool MyFirstHaasPannerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstHaasPannerAudioProcessor::producesMidi() const { return false; }
bool MyFirstHaasPannerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstHaasPannerAudioProcessor::getTailLengthSeconds() const { return maxDelayMilliseconds * 0.001; }

//==============================================================================
int MyFirstHaasPannerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstHaasPannerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstHaasPannerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstHaasPannerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstHaasPannerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstHaasPannerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstHaasPannerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstHaasPannerAudioProcessor();
}
