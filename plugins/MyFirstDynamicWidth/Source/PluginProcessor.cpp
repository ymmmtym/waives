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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 100.0f ? 1 : 0) + " ms";
    }

    juce::String formatBassMono (float hertz, int)
    {
        return hertz < 0.5f ? juce::String ("Off") : juce::String (hertz, 0) + " Hz";
    }

    float parseNumber (const juce::String& text)
    {
        // "Off" has no digits, so this lands on 0 Hz and turns the filter off.
        return text.retainCharacters ("0123456789.-").getFloatValue();
    }

    constexpr double smoothingSeconds = 0.02;

    // The widest the dynamic stage may push the side gain: 200 % width times
    // the 1 + dynamics factor, kept below 4 so a stray automation jump cannot
    // turn into a huge side boost.
    constexpr float maximumSideGain = 4.0f;

    // Below the threshold the dynamic stage needs this much range to reach its
    // full opening, so the knee is not a hard switch at the threshold.
    constexpr float dynamicRangeDb = 20.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDynamicWidthAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::dynamics, versionHint }, "Dynamics",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 200.0f, 20.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (20.0f, 1000.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bassMono, versionHint }, "Bass Mono",
        juce::NormalisableRange<float> { 0.0f, 500.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatBassMono)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDynamicWidthAudioProcessor::MyFirstDynamicWidthAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    widthParameter     = apvts.getRawParameterValue (ParamIDs::width);
    dynamicsParameter  = apvts.getRawParameterValue (ParamIDs::dynamics);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    bassMonoParameter  = apvts.getRawParameterValue (ParamIDs::bassMono);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDynamicWidthAudioProcessor::~MyFirstDynamicWidthAudioProcessor() = default;

//==============================================================================
void MyFirstDynamicWidthAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWidth.reset (sampleRate, smoothingSeconds);
    smoothedDynamics.reset (sampleRate, smoothingSeconds);
    smoothedOutput.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedWidth.setCurrentAndTargetValue (widthParameter->load() * 0.01f);
    smoothedDynamics.setCurrentAndTargetValue (dynamicsParameter->load() * 0.01f);
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    envelope.reset();
    envelope.setTimes (sampleRate, (double) attackParameter->load(),
                       (double) releaseParameter->load());

    sideHighPass.reset();
    bassMonoActive = bassMonoParameter->load() > 0.5f;
}

void MyFirstDynamicWidthAudioProcessor::releaseResources()
{
}

bool MyFirstDynamicWidthAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDynamicWidthAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDynamicWidthAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDynamicWidthAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedDynamics.setTargetValue (
        juce::jlimit (0.0f, 1.0f, dynamicsParameter->load() * 0.01f));
    smoothedOutput.setTargetValue (
        juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 24.0f, outputParameter->load())));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    envelope.setTimes (sampleRate, (double) attackParameter->load(),
                       (double) releaseParameter->load());

    const auto bassMonoFrequency = bassMonoParameter->load();
    const auto useBassMono = bassMonoFrequency > 0.5f;

    // Entering or leaving the bass-mono stage leaves stale state behind, so
    // clear it on the transition rather than on every block.
    if (useBassMono != bassMonoActive)
    {
        sideHighPass.reset();
        bassMonoActive = useBassMono;
    }

    if (useBassMono)
        sideHighPass.setCoefficients (
            waives::dsp::highPass (sampleRate, (double) bassMonoFrequency, 0.7071));

    const auto thresholdDb = thresholdParameter->load();
    const auto canWiden = numChannels > 1;
    auto lastSideGain = 1.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto width = smoothedWidth.getNextValue();
        const auto dynamics = smoothedDynamics.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = canWiden ? buffer.getSample (1, sample) : dryLeft;

        const auto mid  = 0.5f * (dryLeft + dryRight);
        auto side = 0.5f * (dryLeft - dryRight);

        const auto envelopeValue = envelope.processSample (side);
        const auto envelopeDb = juce::Decibels::gainToDecibels (envelopeValue, -100.0f);
        const auto opening = juce::jlimit (0.0f, 1.0f,
                                           (thresholdDb - envelopeDb) / dynamicRangeDb);

        const auto sideGainValue = juce::jlimit (0.0f, maximumSideGain,
                                                 width * (1.0f + dynamics * opening));

        if (useBassMono)
            side = sideHighPass.processSample (side);

        const auto shapedSide = side * sideGainValue;
        const auto outLeft  = (mid + shapedSide) * outputGain;
        const auto outRight = (mid - shapedSide) * outputGain;

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (canWiden)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);

        lastSideGain = sideGainValue;
    }

    sideGain.store (lastSideGain, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDynamicWidthAudioProcessor::createEditor()
{
    return new MyFirstDynamicWidthAudioProcessorEditor (*this);
}

bool MyFirstDynamicWidthAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDynamicWidthAudioProcessor::getName() const
{
    return "MyFirstDynamicWidth";
}

bool MyFirstDynamicWidthAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDynamicWidthAudioProcessor::producesMidi() const { return false; }
bool MyFirstDynamicWidthAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDynamicWidthAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDynamicWidthAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDynamicWidthAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDynamicWidthAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDynamicWidthAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDynamicWidthAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDynamicWidthAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDynamicWidthAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDynamicWidthAudioProcessor();
}
