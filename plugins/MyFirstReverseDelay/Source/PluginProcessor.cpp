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

    // Hosts and the CLAP validator require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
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

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    constexpr float maximumTimeSeconds = 2.0f;
    constexpr int   minimumWindowSamples = 16;

    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstReverseDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        makeLogRange (20.0f, 2000.0f, 400.0f), 400.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstReverseDelayAudioProcessor::MyFirstReverseDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeParameter     = apvts.getRawParameterValue (ParamIDs::time);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    spreadParameter   = apvts.getRawParameterValue (ParamIDs::spread);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstReverseDelayAudioProcessor::~MyFirstReverseDelayAudioProcessor() = default;

//==============================================================================
void MyFirstReverseDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // A sweep reads from window + 2 * window samples in the past.
    const auto capacity = (int) std::ceil (sampleRate * (3.0 * (double) maximumTimeSeconds + 0.1)) + 8;

    for (auto& line : delayLines)
        line.prepare (2, capacity);

    reverseCounter = 0;

    const auto maximumWindow = (float) (capacity - 4) / 3.0f;

    smoothedDelaySamples.reset (sampleRate, rampSeconds);
    smoothedSpread.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    // Whole samples keep the read step exactly one sample per output sample,
    // so the reversed material plays at its original speed.
    smoothedDelaySamples.setCurrentAndTargetValue (std::round (juce::jlimit (
        (float) minimumWindowSamples, maximumWindow,
        timeParameter->load() * 0.001f * (float) sampleRate)));

    smoothedSpread.setCurrentAndTargetValue (spreadParameter->load() * 0.01f);

    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstReverseDelayAudioProcessor::releaseResources()
{
}

bool MyFirstReverseDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstReverseDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstReverseDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstReverseDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), 2);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto maximumWindow = (float) (delayLines[0].getCapacity() - 4) / 3.0f;

    smoothedDelaySamples.setTargetValue (std::round (juce::jlimit (
        (float) minimumWindowSamples, maximumWindow,
        timeParameter->load() * 0.001f * (float) sampleRate)));

    smoothedSpread.setTargetValue (spreadParameter->load() * 0.01f);

    const auto feedbackGain = juce::jlimit (0.0f, 0.9f, feedbackParameter->load() * 0.01f);
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto window = juce::jmax (minimumWindowSamples,
                                        (int) std::round (smoothedDelaySamples.getNextValue()));

        // A quarter window, not a half: swapping the two taps is what the
        // crossfade already does, so a half-window offset changes nothing.
        const auto spreadOffset = (int) std::round (smoothedSpread.getNextValue()
                                                    * 0.25f * (float) window);

        if (reverseCounter >= window)
            reverseCounter %= window;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto phaseA = reverseCounter + (channel == 1 ? spreadOffset : 0);

            if (phaseA >= window)
                phaseA -= window;

            auto phaseB = phaseA + window / 2;

            if (phaseB >= window)
                phaseB -= window;

            // Two taps half a window apart, each sweeping backwards through the
            // history, so the output never jumps at a window boundary.
            const auto delayA = (float) (window + 2 * phaseA);
            const auto delayB = (float) (window + 2 * phaseB);
            const auto gainA = 1.0f - std::abs (2.0f * (float) phaseA / (float) window - 1.0f);

            const auto reversed = delayLines[(size_t) channel].read (channel, delayA) * gainA
                                  + delayLines[(size_t) channel].read (channel, delayB) * (1.0f - gainA);

            const auto input = buffer.getSample (channel, sample);

            delayLines[(size_t) channel].write (channel, input + reversed * feedbackGain);
            buffer.setSample (channel, sample, input * (1.0f - wet) + reversed * wet);
        }

        for (int channel = 0; channel < numChannels; ++channel)
            delayLines[(size_t) channel].advance();

        ++reverseCounter;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstReverseDelayAudioProcessor::createEditor()
{
    return new MyFirstReverseDelayAudioProcessorEditor (*this);
}

bool MyFirstReverseDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstReverseDelayAudioProcessor::getName() const
{
    return "MyFirstReverseDelay";
}

bool MyFirstReverseDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstReverseDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstReverseDelayAudioProcessor::isMidiEffect() const { return false; }

double MyFirstReverseDelayAudioProcessor::getTailLengthSeconds() const
{
    // The oldest tap is three windows behind the write head.
    return 3.0 * (double) maximumTimeSeconds;
}

//==============================================================================
int MyFirstReverseDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstReverseDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstReverseDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstReverseDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstReverseDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstReverseDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstReverseDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstReverseDelayAudioProcessor();
}
