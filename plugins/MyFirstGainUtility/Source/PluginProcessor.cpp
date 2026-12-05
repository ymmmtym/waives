#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz < 1.0f)
            return "Off";

        return juce::String (std::round (hertz), 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.equalsIgnoreCase ("off"))
            return 0.0f;

        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    // The low-pass is always run so the mono blend can be smoothed in and out;
    // the frequency parameter itself is clamped to something audible.
    double splitFrequency (float hertz) noexcept
    {
        return hertz > 1.0f ? (double) hertz : 120.0;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGainUtilityAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::inputTrim, versionHint }, "Input Trim",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::outputTrim, versionHint }, "Output Trim",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::polarity, versionHint }, "Invert Polarity", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bassMono, versionHint }, "Bass Mono",
        juce::NormalisableRange<float> { 0.0f, 400.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstGainUtilityAudioProcessor::MyFirstGainUtilityAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    inputTrimParameter  = apvts.getRawParameterValue (ParamIDs::inputTrim);
    outputTrimParameter = apvts.getRawParameterValue (ParamIDs::outputTrim);
    polarityParameter   = apvts.getRawParameterValue (ParamIDs::polarity);
    bassMonoParameter   = apvts.getRawParameterValue (ParamIDs::bassMono);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstGainUtilityAudioProcessor::~MyFirstGainUtilityAudioProcessor() = default;

//==============================================================================
void MyFirstGainUtilityAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedInputGain.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedPolarity.reset (sampleRate, rampSeconds);
    smoothedMonoBlend.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedInputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (inputTrimParameter->load()));
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputTrimParameter->load()));
    smoothedPolarity.setCurrentAndTargetValue (polarityParameter->load() > 0.5f ? -1.0f : 1.0f);
    smoothedMonoBlend.setCurrentAndTargetValue (bassMonoParameter->load() > 1.0f ? 1.0f : 0.0f);
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the trims.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    lastSplitHz = (float) splitFrequency (bassMonoParameter->load());

    for (auto& filter : splitFilters)
    {
        filter.reset();
        filter.setCoefficients (waives::dsp::lowPass (sampleRate, lastSplitHz,
                                                      0.70710678118654752440));
    }
}

void MyFirstGainUtilityAudioProcessor::releaseResources()
{
}

bool MyFirstGainUtilityAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstGainUtilityAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstGainUtilityAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstGainUtilityAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedInputGain.setTargetValue (juce::Decibels::decibelsToGain (inputTrimParameter->load()));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputTrimParameter->load()));
    smoothedPolarity.setTargetValue (polarityParameter->load() > 0.5f ? -1.0f : 1.0f);
    smoothedMonoBlend.setTargetValue (bassMonoParameter->load() > 1.0f ? 1.0f : 0.0f);
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // Retune only when the split moves; resetting the state on every block
    // would click, but leaving stale state behind a new coefficient set rings.
    const auto splitHz = (float) splitFrequency (bassMonoParameter->load());

    if (std::abs (splitHz - lastSplitHz) > 0.01f)
    {
        const auto split = waives::dsp::lowPass (sampleRate, splitHz, 0.70710678118654752440);

        for (auto& filter : splitFilters)
        {
            filter.reset();
            filter.setCoefficients (split);
        }

        lastSplitHz = splitHz;
    }

    std::array<float, 2> lowBand {};

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto gain = smoothedInputGain.getNextValue()
                              * smoothedOutputGain.getNextValue()
                              * smoothedPolarity.getNextValue();
        const auto blend = smoothedMonoBlend.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
            lowBand[(size_t) channel] = splitFilters[(size_t) channel].processSample (
                buffer.getSample (channel, sample));

        const auto lowMono = numChannels == 2 ? 0.5f * (lowBand[0] + lowBand[1]) : lowBand[0];

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto low = lowBand[(size_t) channel];

            // Everything below the split is replaced by its mono sum; the rest
            // of the signal is untouched, so width above the split survives.
            const auto processed = gain * (input - blend * low + blend * lowMono);

            buffer.setSample (channel, sample, input + wet * (processed - input));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGainUtilityAudioProcessor::createEditor()
{
    return new MyFirstGainUtilityAudioProcessorEditor (*this);
}

bool MyFirstGainUtilityAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGainUtilityAudioProcessor::getName() const
{
    return "MyFirstGainUtility";
}

bool MyFirstGainUtilityAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGainUtilityAudioProcessor::producesMidi() const { return false; }
bool MyFirstGainUtilityAudioProcessor::isMidiEffect() const { return false; }
double MyFirstGainUtilityAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstGainUtilityAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGainUtilityAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGainUtilityAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGainUtilityAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGainUtilityAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGainUtilityAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGainUtilityAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGainUtilityAudioProcessor();
}
