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

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 999.5f)
            return juce::String (hertz / 1000.0f, 2) + " kHz";

        return juce::String (hertz, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr float crossoverQ = 0.7071f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowSend, versionHint }, "Low Send",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midSend, versionHint }, "Mid Send",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highSend, versionHint }, "High Send",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        makeLogRange (40.0f, 1000.0f, 200.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        makeLogRange (500.0f, 16000.0f, 3000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Size",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandReverbAudioProcessor::MyFirstMultibandReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowSendParameter       = apvts.getRawParameterValue (ParamIDs::lowSend);
    midSendParameter       = apvts.getRawParameterValue (ParamIDs::midSend);
    highSendParameter      = apvts.getRawParameterValue (ParamIDs::highSend);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    sizeParameter          = apvts.getRawParameterValue (ParamIDs::size);
    dampingParameter       = apvts.getRawParameterValue (ParamIDs::damping);
    widthParameter         = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandReverbAudioProcessor::~MyFirstMultibandReverbAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // Bands are filtered sample by sample into fixed-size chunks, so a host
    // that hands over a longer block than it promised still stays in bounds.
    chunkSize = juce::jlimit (32, 1024, samplesPerBlock > 0 ? samplesPerBlock : 512);

    for (auto& buffer : bandBuffers)
        buffer.setSize (2, chunkSize, false, true, true);

    wetBuffer.setSize (2, chunkSize, false, true, true);

    for (auto& reverb : reverbs)
    {
        reverb.setSampleRate (sampleRate);
        reverb.reset();
    }

    constexpr double rampSeconds = 0.02;

    smoothedLowSend.reset (sampleRate, rampSeconds);
    smoothedMidSend.reset (sampleRate, rampSeconds);
    smoothedHighSend.reset (sampleRate, rampSeconds);
    smoothedLowCrossover.reset (sampleRate, 0.05);
    smoothedHighCrossover.reset (sampleRate, 0.05);
    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedLowSend.setCurrentAndTargetValue (lowSendParameter->load() * 0.01f);
    smoothedMidSend.setCurrentAndTargetValue (midSendParameter->load() * 0.01f);
    smoothedHighSend.setCurrentAndTargetValue (highSendParameter->load() * 0.01f);
    smoothedLowCrossover.setCurrentAndTargetValue (lowCrossoverParameter->load());
    smoothedHighCrossover.setCurrentAndTargetValue (highCrossoverParameter->load());
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    for (auto& filter : lowFilters)         filter.reset();
    for (auto& filter : midHighPassFilters) filter.reset();
    for (auto& filter : midLowPassFilters)  filter.reset();
    for (auto& filter : highFilters)        filter.reset();

    updateCrossovers (sampleRate);
    updateReverbParameters();
}

void MyFirstMultibandReverbAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandReverbAudioProcessor::updateCrossovers (double sampleRate)
{
    const auto low = smoothedLowCrossover.getNextValue();
    // The two crossovers are independent controls; keep the high one above the
    // low one so the mid band cannot collapse to nothing.
    const auto high = std::max (smoothedHighCrossover.getNextValue(), low * 1.5f);

    for (int channel = 0; channel < 2; ++channel)
    {
        lowFilters[(size_t) channel].setCoefficients (
            waives::dsp::lowPass (sampleRate, low, crossoverQ));
        midHighPassFilters[(size_t) channel].setCoefficients (
            waives::dsp::highPass (sampleRate, low, crossoverQ));
        midLowPassFilters[(size_t) channel].setCoefficients (
            waives::dsp::lowPass (sampleRate, high, crossoverQ));
        highFilters[(size_t) channel].setCoefficients (
            waives::dsp::highPass (sampleRate, high, crossoverQ));
    }
}

void MyFirstMultibandReverbAudioProcessor::updateReverbParameters()
{
    juce::Reverb::Parameters parameters;
    parameters.roomSize   = juce::jmap (sizeParameter->load(), 0.0f, 100.0f, 0.05f, 0.95f);
    parameters.damping    = juce::jmap (dampingParameter->load(), 0.0f, 100.0f, 0.0f, 1.0f);
    parameters.wetLevel   = 0.33f;   // Reverb scales this by three, so 0.33 is unity.
    parameters.dryLevel   = 0.0f;
    parameters.width      = juce::jmap (widthParameter->load(), 0.0f, 100.0f, 0.0f, 1.0f);
    parameters.freezeMode = 0.0f;

    for (auto& reverb : reverbs)
        reverb.setParameters (parameters);
}

//==============================================================================
void MyFirstMultibandReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedLowSend.setTargetValue (juce::jlimit (0.0f, 1.0f, lowSendParameter->load() * 0.01f));
    smoothedMidSend.setTargetValue (juce::jlimit (0.0f, 1.0f, midSendParameter->load() * 0.01f));
    smoothedHighSend.setTargetValue (juce::jlimit (0.0f, 1.0f, highSendParameter->load() * 0.01f));
    smoothedLowCrossover.setTargetValue (lowCrossoverParameter->load());
    smoothedHighCrossover.setTargetValue (highCrossoverParameter->load());
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    updateReverbParameters();

    const auto tailChannels = juce::jmin (numChannels, 2);

    for (int chunkStart = 0; chunkStart < numSamples; chunkStart += chunkSize)
    {
        const auto length = juce::jmin (chunkSize, numSamples - chunkStart);

        for (auto& band : bandBuffers)
            band.clear (0, length);

        wetBuffer.clear (0, length);

        int retuneCounter = 0;

        for (int i = 0; i < length; ++i)
        {
            if (retuneCounter <= 0)
            {
                updateCrossovers (sampleRate);
                retuneCounter = 32;
            }

            --retuneCounter;

            const auto lowSend  = smoothedLowSend.getNextValue();
            const auto midSend  = smoothedMidSend.getNextValue();
            const auto highSend = smoothedHighSend.getNextValue();

            for (int channel = 0; channel < tailChannels; ++channel)
            {
                const auto channelIndex = (size_t) channel;
                const auto input = buffer.getSample (channel, chunkStart + i);

                const auto low = lowFilters[channelIndex].processSample (input);
                const auto mid = midLowPassFilters[channelIndex].processSample (
                    midHighPassFilters[channelIndex].processSample (input));
                const auto high = highFilters[channelIndex].processSample (input);

                bandBuffers[0].setSample (channel, i, low * lowSend);
                bandBuffers[1].setSample (channel, i, mid * midSend);
                bandBuffers[2].setSample (channel, i, high * highSend);
            }
        }

        for (size_t band = 0; band < reverbs.size(); ++band)
        {
            if (numChannels == 1)
            {
                auto* samples = bandBuffers[band].getWritePointer (0);
                reverbs[band].processMono (samples, length);
                wetBuffer.addFrom (0, 0, bandBuffers[band], 0, 0, length);
            }
            else
            {
                auto* left  = bandBuffers[band].getWritePointer (0);
                auto* right = bandBuffers[band].getWritePointer (1);
                reverbs[band].processStereo (left, right, length);
                wetBuffer.addFrom (0, 0, bandBuffers[band], 0, 0, length);
                wetBuffer.addFrom (1, 0, bandBuffers[band], 1, 0, length);
            }
        }

        for (int i = 0; i < length; ++i)
        {
            const auto wet = smoothedMix.getNextValue();
            const auto gain = smoothedOutputGain.getNextValue();

            for (int channel = 0; channel < tailChannels; ++channel)
            {
                const auto dry = buffer.getSample (channel, chunkStart + i);
                const auto reverberated = wetBuffer.getSample (channel, i);

                // Output trims the reverb return only: a settled bypass or a
                // 0 % mix must return the input unchanged whatever Output says.
                buffer.setSample (channel, chunkStart + i,
                                  dry * (1.0f - wet) + reverberated * wet * gain);
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandReverbAudioProcessor::createEditor()
{
    return new MyFirstMultibandReverbAudioProcessorEditor (*this);
}

bool MyFirstMultibandReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandReverbAudioProcessor::getName() const
{
    return "MyFirstMultibandReverb";
}

bool MyFirstMultibandReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandReverbAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMultibandReverbAudioProcessor::getTailLengthSeconds() const { return 5.0; }

//==============================================================================
int MyFirstMultibandReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandReverbAudioProcessor();
}
