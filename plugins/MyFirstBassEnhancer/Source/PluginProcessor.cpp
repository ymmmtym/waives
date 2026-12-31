#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // A range whose 0..1 midpoint lands on `centre`, i.e. a log-style control.
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatHertz (float hertz, int)
    {
        const auto rounded = std::round (hertz);

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto numeric = text.trim().getFloatValue();
        return text.containsIgnoreCase ("kHz") ? numeric * 1000.0f : numeric;
    }

    // Fourth-order Linkwitz-Riley: two identical Q = 0.707 sections per band.
    constexpr double sectionQ = 0.7071067811865476;

    // The shaper is only ever scale-compensated at the very top of the drive
    // range; below that the harmonics ride with the drive control by design.
    constexpr float harmonicHeadroom = 0.5f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBassEnhancerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::focus, versionHint }, "Focus",
        makeLogRange (80.0f, 600.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 36.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstBassEnhancerAudioProcessor::MyFirstBassEnhancerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    focusParameter  = apvts.getRawParameterValue (ParamIDs::focus);
    driveParameter  = apvts.getRawParameterValue (ParamIDs::drive);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstBassEnhancerAudioProcessor::~MyFirstBassEnhancerAudioProcessor() = default;

//==============================================================================
void MyFirstBassEnhancerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from the processed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    for (auto& channelFilters : lowPassFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    for (auto& channelFilters : highPassFilters)
        for (auto& filter : channelFilters)
            filter.reset();

    lastFocusFrequency = -1.0f;
    lastFocusSampleRate = 0.0;
}

void MyFirstBassEnhancerAudioProcessor::releaseResources()
{
}

bool MyFirstBassEnhancerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstBassEnhancerAudioProcessor::updateFilters (double sampleRate, float focus)
{
    for (size_t section = 0; section < 2; ++section)
    {
        const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, focus, sectionQ);
        const auto highCoefficients = waives::dsp::highPass (sampleRate, focus, sectionQ);

        for (int channel = 0; channel < maxChannels; ++channel)
        {
            auto& low = lowPassFilters[(size_t) channel][section];
            low.setCoefficients (lowCoefficients);
            low.reset();

            auto& high = highPassFilters[(size_t) channel][section];
            high.setCoefficients (highCoefficients);
            high.reset();
        }
    }

    lastFocusFrequency = focus;
    lastFocusSampleRate = sampleRate;
}

void MyFirstBassEnhancerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstBassEnhancerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstBassEnhancerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto focus = focusParameter->load();

    // Retuning per block keeps the coefficient maths off the sample loop, and
    // the reset stops the old band edge ringing through the new one.
    if (std::abs (focus - lastFocusFrequency) > 1.0e-6f
        || std::abs (sampleRate - lastFocusSampleRate) > 1.0e-9)
    {
        updateFilters (sampleRate, focus);
    }

    const auto driveGain = juce::Decibels::decibelsToGain (driveParameter->load());
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto& low  = lowPassFilters[(size_t) channel];
            auto& high = highPassFilters[(size_t) channel];
            const auto input = buffer.getSample (channel, sample);

            const auto lowBand = low[1].processSample (low[0].processSample (input));

            // tanh is odd, so the shaper adds odd harmonics and no DC. The high
            // pass then drops the fundamental, leaving overtones only.
            const auto shaped = std::tanh (lowBand * driveGain);
            const auto harmonics = high[1].processSample (high[0].processSample (shaped));

            buffer.setSample (channel, sample,
                              (input + harmonics * harmonicHeadroom * wet) * outputGain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBassEnhancerAudioProcessor::createEditor()
{
    return new MyFirstBassEnhancerAudioProcessorEditor (*this);
}

bool MyFirstBassEnhancerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBassEnhancerAudioProcessor::getName() const
{
    return "MyFirstBassEnhancer";
}

bool MyFirstBassEnhancerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBassEnhancerAudioProcessor::producesMidi() const { return false; }
bool MyFirstBassEnhancerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstBassEnhancerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstBassEnhancerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstBassEnhancerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstBassEnhancerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstBassEnhancerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstBassEnhancerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstBassEnhancerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBassEnhancerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBassEnhancerAudioProcessor();
}
