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
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        return std::round (hertz) >= 1000.0f
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (hertz, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    juce::String formatQ (float q, int) { return juce::String (q, 2); }

    // Recomputing four coefficients every 32 samples keeps a knob move smooth
    // without doing the trig per sample.
    constexpr int coefficientInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSidechainFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highPass, versionHint }, "High Pass",
        makeLogRange (20.0f, 2000.0f, 120.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highPassQ, versionHint }, "High Pass Q",
        juce::NormalisableRange<float> { 0.5f, 4.0f, 0.01f }, 0.71f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowPass, versionHint }, "Low Pass",
        makeLogRange (500.0f, 20000.0f, 4000.0f), 18000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowPassQ, versionHint }, "Low Pass Q",
        juce::NormalisableRange<float> { 0.5f, 4.0f, 0.01f }, 0.71f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSidechainFilterAudioProcessor::MyFirstSidechainFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    highPassParameter  = apvts.getRawParameterValue (ParamIDs::highPass);
    highPassQParameter = apvts.getRawParameterValue (ParamIDs::highPassQ);
    lowPassParameter   = apvts.getRawParameterValue (ParamIDs::lowPass);
    lowPassQParameter  = apvts.getRawParameterValue (ParamIDs::lowPassQ);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSidechainFilterAudioProcessor::~MyFirstSidechainFilterAudioProcessor() = default;

//==============================================================================
void MyFirstSidechainFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    smoothedHighPass.reset (sampleRate, 0.02);
    smoothedHighPass.setCurrentAndTargetValue (highPassParameter->load());

    smoothedHighPassQ.reset (sampleRate, 0.02);
    smoothedHighPassQ.setCurrentAndTargetValue (highPassQParameter->load());

    smoothedLowPass.reset (sampleRate, 0.02);
    smoothedLowPass.setCurrentAndTargetValue (lowPassParameter->load());

    smoothedLowPassQ.reset (sampleRate, 0.02);
    smoothedLowPassQ.setCurrentAndTargetValue (lowPassQParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    for (auto& filter : highPassFilters)
        filter.reset();

    for (auto& filter : lowPassFilters)
        filter.reset();

    applyCoefficients ((double) highPassParameter->load(), (double) highPassQParameter->load(),
                       (double) lowPassParameter->load(), (double) lowPassQParameter->load());
}

void MyFirstSidechainFilterAudioProcessor::releaseResources()
{
}

bool MyFirstSidechainFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstSidechainFilterAudioProcessor::applyCoefficients (double highPassHz, double highPassQ,
                                                              double lowPassHz, double lowPassQ) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto highCoefficients = waives::dsp::highPass (sampleRate, highPassHz, highPassQ);
    const auto lowCoefficients  = waives::dsp::lowPass (sampleRate, lowPassHz, lowPassQ);

    for (size_t channel = 0; channel < highPassFilters.size(); ++channel)
    {
        highPassFilters[channel].setCoefficients (highCoefficients);
        lowPassFilters[channel].setCoefficients (lowCoefficients);
    }
}

//==============================================================================
void MyFirstSidechainFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSidechainFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSidechainFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                            bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    juce::ScopedNoDenormals noDenormals;

    smoothedHighPass.setTargetValue (highPassParameter->load());
    smoothedHighPassQ.setTargetValue (highPassQParameter->load());
    smoothedLowPass.setTargetValue (lowPassParameter->load());
    smoothedLowPassQ.setTargetValue (lowPassQParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, (int) highPassFilters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto highPassHz = smoothedHighPass.getNextValue();
        const auto highPassQ  = smoothedHighPassQ.getNextValue();
        const auto lowPassHz  = smoothedLowPass.getNextValue();
        const auto lowPassQ   = smoothedLowPassQ.getNextValue();
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet        = smoothedWet.getNextValue();

        if (sample % coefficientInterval == 0)
            applyCoefficients ((double) highPassHz, (double) highPassQ,
                               (double) lowPassHz, (double) lowPassQ);

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = lowPassFilters[(size_t) channel].processSample (
                highPassFilters[(size_t) channel].processSample (dry));
            const auto processed = filtered * outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSidechainFilterAudioProcessor::createEditor()
{
    return new MyFirstSidechainFilterAudioProcessorEditor (*this);
}

bool MyFirstSidechainFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSidechainFilterAudioProcessor::getName() const
{
    return "MyFirstSidechainFilter";
}

bool MyFirstSidechainFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSidechainFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstSidechainFilterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSidechainFilterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSidechainFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSidechainFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSidechainFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSidechainFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSidechainFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSidechainFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSidechainFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSidechainFilterAudioProcessor();
}
