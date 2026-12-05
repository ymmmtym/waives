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

    // Recomputing the two shelves every 32 samples keeps a knob move smooth
    // without doing four trig calls per sample.
    constexpr int coefficientInterval = 32;

    // A shelf slope near 1 gives the broad, gentle transition a tilt control
    // wants; a steeper one would leave a flat plateau and a narrow hinge.
    constexpr double shelfSlope = 0.9;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTiltEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tilt, versionHint }, "Tilt",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (200.0f, 4000.0f, 700.0f), 700.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstTiltEQAudioProcessor::MyFirstTiltEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    tiltParameter      = apvts.getRawParameterValue (ParamIDs::tilt);
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTiltEQAudioProcessor::~MyFirstTiltEQAudioProcessor() = default;

//==============================================================================
void MyFirstTiltEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedTilt.reset (sampleRate, 0.02);
    smoothedTilt.setCurrentAndTargetValue (tiltParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    pivotFrequency = -1.0f;
    applyCoefficients (smoothedTilt.getCurrentValue(),
                       (double) frequencyParameter->load(), true);
}

void MyFirstTiltEQAudioProcessor::releaseResources()
{
}

bool MyFirstTiltEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstTiltEQAudioProcessor::applyCoefficients (float tiltDb, double pivotHz,
                                                     bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    pivotFrequency = (float) pivotHz;

    // The RBJ shelves are only identity up to rounding, and FMA makes that
    // rounding audible to a bit-exact test. Swap in the exact identity at 0 dB.
    const auto flat = std::abs (tiltDb) < 1.0e-4f;

    const auto lowCoefficients  = flat ? waives::dsp::identity()
                                       : waives::dsp::lowShelf (sampleRate, pivotHz, -tiltDb,
                                                                shelfSlope);
    const auto highCoefficients = flat ? waives::dsp::identity()
                                       : waives::dsp::highShelf (sampleRate, pivotHz, tiltDb,
                                                                 shelfSlope);

    for (size_t channel = 0; channel < lowShelfFilters.size(); ++channel)
    {
        lowShelfFilters[channel].setCoefficients (lowCoefficients);
        highShelfFilters[channel].setCoefficients (highCoefficients);

        if (resetState || flat)
        {
            lowShelfFilters[channel].reset();
            highShelfFilters[channel].reset();
        }
    }
}

//==============================================================================
void MyFirstTiltEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTiltEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTiltEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                   bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto pivot = frequencyParameter->load();

    // The pivot is not smoothed, so a change resets the shelves: carrying the
    // old frequency's state into the new coefficients would ring.
    if (std::abs (pivot - pivotFrequency) > 0.01f * juce::jmax (1.0f, pivotFrequency))
        applyCoefficients (smoothedTilt.getCurrentValue(), (double) pivot, true);

    smoothedTilt.setTargetValue (tiltParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, (int) lowShelfFilters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto tiltDb = smoothedTilt.getNextValue();

        if (sample % coefficientInterval == 0)
            applyCoefficients (tiltDb, (double) pivot, false);

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = highShelfFilters[(size_t) channel].processSample (
                lowShelfFilters[(size_t) channel].processSample (dry));
            const auto processed = filtered * outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTiltEQAudioProcessor::createEditor()
{
    return new MyFirstTiltEQAudioProcessorEditor (*this);
}

bool MyFirstTiltEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTiltEQAudioProcessor::getName() const
{
    return "MyFirstTiltEQ";
}

bool MyFirstTiltEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTiltEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstTiltEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstTiltEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstTiltEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTiltEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTiltEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTiltEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTiltEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTiltEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTiltEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTiltEQAudioProcessor();
}
