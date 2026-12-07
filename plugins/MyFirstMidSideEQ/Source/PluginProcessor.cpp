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

    // Recomputing the four shelves every 32 samples keeps a knob move smooth
    // without doing eight trig calls per sample.
    constexpr int coefficientInterval = 32;

    // A shelf slope near 1 gives the broad transition an EQ band wants.
    constexpr double shelfSlope = 0.9;

    constexpr float flatGainDb = 1.0e-4f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    auto addGain = [&layout] (const char* id, const char* name, float defaultDb)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { -15.0f, 15.0f, 0.01f }, defaultDb,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));
    };

    auto addFrequency = [&layout] (const char* id, const char* name,
                                   float minHz, float maxHz, float defaultHz)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            makeLogRange (minHz, maxHz, defaultHz), defaultHz,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatHertz)
                .withValueFromStringFunction (parseHertz)));
    };

    addGain (ParamIDs::midLowGain, "Mid Low Gain", 0.0f);
    addFrequency (ParamIDs::midLowFreq, "Mid Low Frequency", 40.0f, 800.0f, 120.0f);
    addGain (ParamIDs::midHighGain, "Mid High Gain", 0.0f);
    addFrequency (ParamIDs::midHighFreq, "Mid High Frequency", 1500.0f, 16000.0f, 6000.0f);

    addGain (ParamIDs::sideLowGain, "Side Low Gain", 0.0f);
    addFrequency (ParamIDs::sideLowFreq, "Side Low Frequency", 40.0f, 800.0f, 120.0f);
    addGain (ParamIDs::sideHighGain, "Side High Gain", 0.0f);
    addFrequency (ParamIDs::sideHighFreq, "Side High Frequency", 1500.0f, 16000.0f, 6000.0f);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMidSideEQAudioProcessor::MyFirstMidSideEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    midLowGainParameter   = apvts.getRawParameterValue (ParamIDs::midLowGain);
    midLowFreqParameter   = apvts.getRawParameterValue (ParamIDs::midLowFreq);
    midHighGainParameter  = apvts.getRawParameterValue (ParamIDs::midHighGain);
    midHighFreqParameter  = apvts.getRawParameterValue (ParamIDs::midHighFreq);
    sideLowGainParameter  = apvts.getRawParameterValue (ParamIDs::sideLowGain);
    sideLowFreqParameter  = apvts.getRawParameterValue (ParamIDs::sideLowFreq);
    sideHighGainParameter = apvts.getRawParameterValue (ParamIDs::sideHighGain);
    sideHighFreqParameter = apvts.getRawParameterValue (ParamIDs::sideHighFreq);
    outputParameter       = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter       = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideEQAudioProcessor::~MyFirstMidSideEQAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto prepareSmoother = [] (juce::SmoothedValue<float>& smoother,
                                     float value, double rate)
    {
        smoother.reset (rate, 0.02);
        smoother.setCurrentAndTargetValue (value);
    };

    prepareSmoother (smoothedMidLowGain,   midLowGainParameter->load(),   sampleRate);
    prepareSmoother (smoothedMidHighGain,  midHighGainParameter->load(),  sampleRate);
    prepareSmoother (smoothedSideLowGain,  sideLowGainParameter->load(),  sampleRate);
    prepareSmoother (smoothedSideHighGain, sideHighGainParameter->load(), sampleRate);
    prepareSmoother (smoothedOutputDb,     outputParameter->load(),       sampleRate);
    prepareSmoother (smoothedWet, bypassParameter->load() > 0.5f ? 0.0f : 1.0f, sampleRate);

    currentMidLowHz   = (double) midLowFreqParameter->load();
    currentMidHighHz  = (double) midHighFreqParameter->load();
    currentSideLowHz  = (double) sideLowFreqParameter->load();
    currentSideHighHz = (double) sideHighFreqParameter->load();

    applyCoefficients (smoothedMidLowGain.getCurrentValue(),
                       smoothedMidHighGain.getCurrentValue(),
                       smoothedSideLowGain.getCurrentValue(),
                       smoothedSideHighGain.getCurrentValue(),
                       currentMidLowHz, currentMidHighHz,
                       currentSideLowHz, currentSideHighHz, true);
}

void MyFirstMidSideEQAudioProcessor::releaseResources()
{
}

bool MyFirstMidSideEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstMidSideEQAudioProcessor::applyCoefficients (float midLowDb, float midHighDb,
                                                        float sideLowDb, float sideHighDb,
                                                        double midLowHz, double midHighHz,
                                                        double sideLowHz, double sideHighHz,
                                                        bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // The RBJ shelves are only identity up to rounding, and FMA makes that
    // rounding audible to a bit-exact test. Swap in the exact identity at 0 dB
    // and drop the state so no tail from the previous setting leaks through.
    const auto midLowFlat   = std::abs (midLowDb)   < flatGainDb;
    const auto midHighFlat  = std::abs (midHighDb)  < flatGainDb;
    const auto sideLowFlat  = std::abs (sideLowDb)  < flatGainDb;
    const auto sideHighFlat = std::abs (sideHighDb) < flatGainDb;

    midLowShelf.setCoefficients (midLowFlat ? waives::dsp::identity()
                                            : waives::dsp::lowShelf (sampleRate, midLowHz,
                                                                     midLowDb, shelfSlope));
    midHighShelf.setCoefficients (midHighFlat ? waives::dsp::identity()
                                              : waives::dsp::highShelf (sampleRate, midHighHz,
                                                                        midHighDb, shelfSlope));
    sideLowShelf.setCoefficients (sideLowFlat ? waives::dsp::identity()
                                              : waives::dsp::lowShelf (sampleRate, sideLowHz,
                                                                       sideLowDb, shelfSlope));
    sideHighShelf.setCoefficients (sideHighFlat ? waives::dsp::identity()
                                                : waives::dsp::highShelf (sampleRate, sideHighHz,
                                                                          sideHighDb, shelfSlope));

    if (resetState || midLowFlat)
        midLowShelf.reset();

    if (resetState || midHighFlat)
        midHighShelf.reset();

    if (resetState || sideLowFlat)
        sideLowShelf.reset();

    if (resetState || sideHighFlat)
        sideHighShelf.reset();
}

//==============================================================================
void MyFirstMidSideEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMidSideEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMidSideEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto midLowHz   = (double) midLowFreqParameter->load();
    const auto midHighHz  = (double) midHighFreqParameter->load();
    const auto sideLowHz  = (double) sideLowFreqParameter->load();
    const auto sideHighHz = (double) sideHighFreqParameter->load();

    // The corners are not smoothed, so moving one resets that band's state:
    // carrying the old frequency's ringing into the new coefficients clicks.
    const auto cornerMoved = [] (double a, double b)
    {
        return std::abs (a - b) > 0.01 * juce::jmax (1.0, b);
    };

    const auto resetState = cornerMoved (midLowHz, currentMidLowHz)
                            || cornerMoved (midHighHz, currentMidHighHz)
                            || cornerMoved (sideLowHz, currentSideLowHz)
                            || cornerMoved (sideHighHz, currentSideHighHz);

    currentMidLowHz   = midLowHz;
    currentMidHighHz  = midHighHz;
    currentSideLowHz  = sideLowHz;
    currentSideHighHz = sideHighHz;

    smoothedMidLowGain.setTargetValue (midLowGainParameter->load());
    smoothedMidHighGain.setTargetValue (midHighGainParameter->load());
    smoothedSideLowGain.setTargetValue (sideLowGainParameter->load());
    smoothedSideHighGain.setTargetValue (sideHighGainParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto stereo = numChannels >= 2;
    auto pendingReset = resetState;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto midLowDb   = smoothedMidLowGain.getNextValue();
        const auto midHighDb  = smoothedMidHighGain.getNextValue();
        const auto sideLowDb  = smoothedSideLowGain.getNextValue();
        const auto sideHighDb = smoothedSideHighGain.getNextValue();

        if (sample % coefficientInterval == 0)
        {
            applyCoefficients (midLowDb, midHighDb, sideLowDb, sideHighDb,
                               midLowHz, midHighHz, sideLowHz, sideHighHz, pendingReset);
            pendingReset = false;
        }

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        const auto left = buffer.getSample (0, sample);
        const auto right = stereo ? buffer.getSample (1, sample) : left;

        auto mid  = 0.5f * (left + right);
        auto side = 0.5f * (left - right);

        mid = midHighShelf.processSample (midLowShelf.processSample (mid));

        if (stereo)
            side = sideHighShelf.processSample (sideLowShelf.processSample (side));

        const auto processedLeft = (mid + side) * outputGain;
        const auto processedRight = (mid - side) * outputGain;

        buffer.setSample (0, sample, left + wet * (processedLeft - left));

        if (stereo)
            buffer.setSample (1, sample, right + wet * (processedRight - right));
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMidSideEQAudioProcessor::createEditor()
{
    return new MyFirstMidSideEQAudioProcessorEditor (*this);
}

bool MyFirstMidSideEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMidSideEQAudioProcessor::getName() const
{
    return "MyFirstMidSideEQ";
}

bool MyFirstMidSideEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMidSideEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstMidSideEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMidSideEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMidSideEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMidSideEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMidSideEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMidSideEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMidSideEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMidSideEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMidSideEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMidSideEQAudioProcessor();
}
