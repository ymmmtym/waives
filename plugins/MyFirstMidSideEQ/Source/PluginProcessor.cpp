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

    // Four shelves are recomputed every 32 samples; that keeps a knob move
    // smooth without four trig calls per sample.
    constexpr int coefficientInterval = 32;

    // A broad shelf slope leaves a gentle transition, which is what a
    // mid/side shaping control wants.
    constexpr double shelfSlope = 0.9;

    constexpr float flatThresholdDb = 1.0e-4f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMidSideEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto gainRange = juce::NormalisableRange<float> { -15.0f, 15.0f, 0.01f };

    const auto addGain = [&layout, gainRange] (const char* id, const char* name)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, gainRange, 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction ([] (float value, int maxLength)
                {
                    return formatDecibels (value, maxLength);
                })));
    };

    addGain (ParamIDs::midLow, "Mid Low");
    addGain (ParamIDs::midHigh, "Mid High");
    addGain (ParamIDs::sideLow, "Side Low");
    addGain (ParamIDs::sideHigh, "Side High");

    const auto addFrequency = [&layout] (const char* id, const char* name)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, makeLogRange (100.0f, 8000.0f, 1000.0f), 1000.0f,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float value, int maxLength)
                {
                    return formatHertz (value, maxLength);
                })
                .withValueFromStringFunction ([] (const juce::String& text)
                {
                    return parseHertz (text);
                })));
    };

    addFrequency (ParamIDs::midFrequency, "Mid Frequency");
    addFrequency (ParamIDs::sideFrequency, "Side Frequency");

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction ([] (float value, int maxLength)
                {
                    return formatDecibels (value, maxLength);
                })));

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
    midLowParameter        = apvts.getRawParameterValue (ParamIDs::midLow);
    midHighParameter       = apvts.getRawParameterValue (ParamIDs::midHigh);
    sideLowParameter       = apvts.getRawParameterValue (ParamIDs::sideLow);
    sideHighParameter      = apvts.getRawParameterValue (ParamIDs::sideHigh);
    midFrequencyParameter  = apvts.getRawParameterValue (ParamIDs::midFrequency);
    sideFrequencyParameter = apvts.getRawParameterValue (ParamIDs::sideFrequency);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMidSideEQAudioProcessor::~MyFirstMidSideEQAudioProcessor() = default;

//==============================================================================
void MyFirstMidSideEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMidLowDb.reset (sampleRate, 0.02);
    smoothedMidLowDb.setCurrentAndTargetValue (midLowParameter->load());
    smoothedMidHighDb.reset (sampleRate, 0.02);
    smoothedMidHighDb.setCurrentAndTargetValue (midHighParameter->load());
    smoothedSideLowDb.reset (sampleRate, 0.02);
    smoothedSideLowDb.setCurrentAndTargetValue (sideLowParameter->load());
    smoothedSideHighDb.reset (sampleRate, 0.02);
    smoothedSideHighDb.setCurrentAndTargetValue (sideHighParameter->load());

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    midFrequencyValue  = -1.0;
    sideFrequencyValue = -1.0;

    applyCoefficients (smoothedMidLowDb.getCurrentValue(),
                       smoothedMidHighDb.getCurrentValue(),
                       smoothedSideLowDb.getCurrentValue(),
                       smoothedSideHighDb.getCurrentValue(),
                       (double) midFrequencyParameter->load(),
                       (double) sideFrequencyParameter->load(),
                       true);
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
                                                       double midHz, double sideHz,
                                                       bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    midFrequencyValue  = midHz;
    sideFrequencyValue = sideHz;

    // The RBJ shelves are only identity up to rounding, and FMA makes that
    // rounding audible to a bit-exact test. Swap in the exact identity at 0 dB,
    // and reset the state so a flat band cannot add the previous signal back.
    const auto midLowFlat   = std::abs (midLowDb)   < flatThresholdDb;
    const auto midHighFlat  = std::abs (midHighDb)  < flatThresholdDb;
    const auto sideLowFlat  = std::abs (sideLowDb)  < flatThresholdDb;
    const auto sideHighFlat = std::abs (sideHighDb) < flatThresholdDb;

    midLowShelf.setCoefficients (midLowFlat
                                     ? waives::dsp::identity()
                                     : waives::dsp::lowShelf (sampleRate, midHz, midLowDb,
                                                              shelfSlope));
    midHighShelf.setCoefficients (midHighFlat
                                      ? waives::dsp::identity()
                                      : waives::dsp::highShelf (sampleRate, midHz, midHighDb,
                                                                shelfSlope));
    sideLowShelf.setCoefficients (sideLowFlat
                                      ? waives::dsp::identity()
                                      : waives::dsp::lowShelf (sampleRate, sideHz, sideLowDb,
                                                               shelfSlope));
    sideHighShelf.setCoefficients (sideHighFlat
                                       ? waives::dsp::identity()
                                       : waives::dsp::highShelf (sampleRate, sideHz, sideHighDb,
                                                                 shelfSlope));

    if (resetState || midLowFlat)   midLowShelf.reset();
    if (resetState || midHighFlat)  midHighShelf.reset();
    if (resetState || sideLowFlat)  sideLowShelf.reset();
    if (resetState || sideHighFlat) sideHighShelf.reset();

    shelvesFlat = midLowFlat && midHighFlat && sideLowFlat && sideHighFlat;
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
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto midHz  = (double) midFrequencyParameter->load();
    const auto sideHz = (double) sideFrequencyParameter->load();

    // The hinges are not smoothed, so a change resets the shelves: carrying the
    // old frequency's state into the new coefficients would ring.
    if (std::abs (midHz - midFrequencyValue) > 0.01 * juce::jmax (1.0, midFrequencyValue)
        || std::abs (sideHz - sideFrequencyValue) > 0.01 * juce::jmax (1.0, sideFrequencyValue))
    {
        applyCoefficients (smoothedMidLowDb.getCurrentValue(),
                           smoothedMidHighDb.getCurrentValue(),
                           smoothedSideLowDb.getCurrentValue(),
                           smoothedSideHighDb.getCurrentValue(),
                           midHz, sideHz, true);
    }

    smoothedMidLowDb.setTargetValue (midLowParameter->load());
    smoothedMidHighDb.setTargetValue (midHighParameter->load());
    smoothedSideLowDb.setTargetValue (sideLowParameter->load());
    smoothedSideHighDb.setTargetValue (sideHighParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    auto* left  = buffer.getWritePointer (0);
    auto* right = numChannels > 1 ? buffer.getWritePointer (1) : nullptr;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto midLowDb   = smoothedMidLowDb.getNextValue();
        const auto midHighDb  = smoothedMidHighDb.getNextValue();
        const auto sideLowDb  = smoothedSideLowDb.getNextValue();
        const auto sideHighDb = smoothedSideHighDb.getNextValue();

        if (sample % coefficientInterval == 0)
            applyCoefficients (midLowDb, midHighDb, sideLowDb, sideHighDb, midHz, sideHz, false);

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wetAmount  = smoothedWet.getNextValue();

        const auto dryLeft  = left[sample];
        const auto dryRight = right != nullptr ? right[sample] : dryLeft;

        float wetLeft, wetRight;

        if (shelvesFlat)
        {
            wetLeft  = dryLeft  * outputGain;
            wetRight = dryRight * outputGain;
        }
        else
        {
            const auto mid  = 0.5f * (dryLeft + dryRight);
            const auto side = 0.5f * (dryLeft - dryRight);

            const auto midOut  = midHighShelf.processSample (midLowShelf.processSample (mid));
            const auto sideOut = sideHighShelf.processSample (sideLowShelf.processSample (side));

            wetLeft  = (midOut + sideOut) * outputGain;
            wetRight = (midOut - sideOut) * outputGain;
        }

        // The shelf chain is zero-latency, so the dry endpoint is the input
        // itself; the wetAmount ramp is the click-free bypass crossfade.
        left[sample] = dryLeft + wetAmount * (wetLeft - dryLeft);

        if (right != nullptr)
            right[sample] = dryRight + wetAmount * (wetRight - dryRight);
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
