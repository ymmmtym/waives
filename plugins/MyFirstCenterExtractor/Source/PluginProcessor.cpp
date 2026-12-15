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

    juce::String formatPercent (float percent, int)
    {
        return juce::String (percent, 1) + " %";
    }

    float parsePercent (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, 1) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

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
    constexpr int    coefficientInterval = 32;
    constexpr double butterworthQ = 0.7071067811865476;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCenterExtractorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bass, versionHint }, "Bass Preserve",
        makeLogRange (20.0f, 1000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstCenterExtractorAudioProcessor::MyFirstCenterExtractorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    amountParameter = apvts.getRawParameterValue (ParamIDs::amount);
    bassParameter   = apvts.getRawParameterValue (ParamIDs::bass);
    widthParameter  = apvts.getRawParameterValue (ParamIDs::width);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCenterExtractorAudioProcessor::~MyFirstCenterExtractorAudioProcessor() = default;

//==============================================================================
void MyFirstCenterExtractorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedAmount.reset (sampleRate, smoothingSeconds);
    smoothedBass.reset (sampleRate, smoothingSeconds);
    smoothedWidth.reset (sampleRate, smoothingSeconds);
    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedAmount.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));
    smoothedBass.setCurrentAndTargetValue (bassParameter->load());
    smoothedWidth.setCurrentAndTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedOutputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with bypass engaged starts dry, so the first block does
    // not fade down from a fully processed signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    bassPreservingLowPass.reset();
    bassPreservingLowPass.setCoefficients (
        waives::dsp::lowPass (sampleRate, bassParameter->load(), butterworthQ));
    coefficientCountdown = coefficientInterval;
}

void MyFirstCenterExtractorAudioProcessor::releaseResources()
{
}

bool MyFirstCenterExtractorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCenterExtractorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCenterExtractorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCenterExtractorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedAmount.setTargetValue (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));
    smoothedBass.setTargetValue (bassParameter->load());
    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto amount     = smoothedAmount.getNextValue();
        const auto bassHz     = smoothedBass.getNextValue();
        const auto width      = smoothedWidth.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        if (--coefficientCountdown <= 0)
        {
            coefficientCountdown = coefficientInterval;
            bassPreservingLowPass.setCoefficients (
                waives::dsp::lowPass (sampleRate, bassHz, butterworthQ));
        }

        if (numChannels >= 2)
        {
            const auto left  = buffer.getSample (0, sample);
            const auto right = buffer.getSample (1, sample);

            const auto mid = 0.5f * (left + right);
            const auto low = bassPreservingLowPass.processSample (mid);

            // Subtract only the centre content above the bass preserve
            // frequency, so the low end of the centre does not disappear.
            const auto centreHigh = mid - low;
            const auto removed = amount * centreHigh;

            auto wetLeft  = left - removed;
            auto wetRight = right - removed;

            const auto outMid  = 0.5f * (wetLeft + wetRight);
            const auto outSide = 0.5f * (wetLeft - wetRight);

            wetLeft  = (outMid + width * outSide) * outputGain;
            wetRight = (outMid - width * outSide) * outputGain;

            buffer.setSample (0, sample, left  + wet * (wetLeft  - left));
            buffer.setSample (1, sample, right + wet * (wetRight - right));
        }
        else
        {
            // A mono stream has no side component, so centre removal would
            // just low-pass it. Leave it intact and only apply the trim/mix.
            const auto input = buffer.getSample (0, sample);
            const auto processed = input * outputGain;

            buffer.setSample (0, sample, input + wet * (processed - input));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCenterExtractorAudioProcessor::createEditor()
{
    return new MyFirstCenterExtractorAudioProcessorEditor (*this);
}

bool MyFirstCenterExtractorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCenterExtractorAudioProcessor::getName() const
{
    return "MyFirstCenterExtractor";
}

bool MyFirstCenterExtractorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCenterExtractorAudioProcessor::producesMidi() const { return false; }
bool MyFirstCenterExtractorAudioProcessor::isMidiEffect() const { return false; }

double MyFirstCenterExtractorAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstCenterExtractorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCenterExtractorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCenterExtractorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCenterExtractorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCenterExtractorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCenterExtractorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCenterExtractorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCenterExtractorAudioProcessor();
}
