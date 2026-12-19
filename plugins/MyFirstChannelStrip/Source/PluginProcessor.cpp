#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <limits>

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
    // stable, so every parameter both formats and parses itself.
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    float parseDecibels (const juce::String& text)
    {
        return text.trim().upToFirstOccurrenceOf (" ", false, false).getFloatValue();
    }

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

    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 1) + " ms"; }

    // "ms" must be tested before "s": every "20 ms" also ends in an "s".
    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("ms"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("s"))
            return trimmed.dropLastCharacters (1).getFloatValue() * 1000.0f;

        return trimmed.getFloatValue();
    }

    juce::String formatRatio (float ratio, int) { return juce::String (ratio, 1) + ":1"; }

    float parseRatio (const juce::String& text)
    {
        return text.trim().upToFirstOccurrenceOf (":", false, false).getFloatValue();
    }

    juce::String formatQ (float q, int) { return juce::String (q, 2); }

    // Recomputing four biquads every 32 samples keeps a knob move smooth without
    // four trig calls per sample.
    constexpr int coefficientInterval = 32;

    constexpr double lowShelfFrequency = 100.0;
    constexpr double highShelfFrequency = 8000.0;
    constexpr double shelfSlope = 0.9;
    constexpr double highPassQ = 0.7071;

    constexpr float flatThresholdDb = 1.0e-4f;

    // Smoothing is applied to the gain in dB; 20 ms is the house standard.
    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstChannelStripAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto decibelAttributes = [] (const char* label)
    {
        return juce::AudioParameterFloatAttributes().withLabel (label)
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels);
    };

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::input, versionHint }, "Input",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::hpfOn, versionHint }, "HPF", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hpf, versionHint }, "HPF Frequency",
        makeLogRange (20.0f, 500.0f, 90.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowGain, versionHint }, "Low",
        juce::NormalisableRange<float> { -15.0f, 15.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midFreq, versionHint }, "Mid Frequency",
        makeLogRange (200.0f, 6000.0f, 1100.0f), 1000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midGain, versionHint }, "Mid",
        juce::NormalisableRange<float> { -15.0f, 15.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::midQ, versionHint }, "Mid Q",
        makeLogRange (0.3f, 4.0f, 1.0f), 0.8f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highGain, versionHint }, "High",
        juce::NormalisableRange<float> { -15.0f, 15.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        makeLogRange (1.0f, 20.0f, 4.0f), 3.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)
            .withValueFromStringFunction (parseRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 6.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        decibelAttributes ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstChannelStripAudioProcessor::MyFirstChannelStripAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    inputParameter     = apvts.getRawParameterValue (ParamIDs::input);
    hpfOnParameter     = apvts.getRawParameterValue (ParamIDs::hpfOn);
    hpfParameter       = apvts.getRawParameterValue (ParamIDs::hpf);
    lowGainParameter   = apvts.getRawParameterValue (ParamIDs::lowGain);
    midFreqParameter   = apvts.getRawParameterValue (ParamIDs::midFreq);
    midGainParameter   = apvts.getRawParameterValue (ParamIDs::midGain);
    midQParameter      = apvts.getRawParameterValue (ParamIDs::midQ);
    highGainParameter  = apvts.getRawParameterValue (ParamIDs::highGain);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    makeupParameter    = apvts.getRawParameterValue (ParamIDs::makeup);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstChannelStripAudioProcessor::~MyFirstChannelStripAudioProcessor() = default;

//==============================================================================
void MyFirstChannelStripAudioProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    for (auto* smoothed : { &smoothedInputDb, &smoothedLowGainDb, &smoothedMidGainDb,
                            &smoothedHighGainDb, &smoothedMakeupDb, &smoothedOutputDb,
                            &smoothedWet })
        smoothed->reset (sampleRate, smoothingSeconds);

    smoothedInputDb.setCurrentAndTargetValue (inputParameter->load());
    smoothedLowGainDb.setCurrentAndTargetValue (lowGainParameter->load());
    smoothedMidGainDb.setCurrentAndTargetValue (midGainParameter->load());
    smoothedHighGainDb.setCurrentAndTargetValue (highGainParameter->load());
    smoothedMakeupDb.setCurrentAndTargetValue (makeupParameter->load());
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    currentGainReductionDb = 0.0f;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);

    tunedValues.fill (std::numeric_limits<float>::quiet_NaN());
    updateCoefficients (true);
}

void MyFirstChannelStripAudioProcessor::releaseResources()
{
}

bool MyFirstChannelStripAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstChannelStripAudioProcessor::updateCoefficients (bool resetState) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto hpfOn = hpfOnParameter->load() > 0.5f;
    const auto hpfHz = hpfParameter->load();
    const auto lowDb = smoothedLowGainDb.getCurrentValue();
    const auto midHz = midFreqParameter->load();
    const auto midDb = smoothedMidGainDb.getCurrentValue();
    const auto midQ = midQParameter->load();
    const auto highDb = smoothedHighGainDb.getCurrentValue();

    const std::array<float, 7> wanted { hpfOn ? 1.0f : 0.0f, hpfHz, lowDb, midHz, midDb, midQ, highDb };

    if (! resetState && wanted == tunedValues)
        return;

    tunedValues = wanted;

    // The RBJ filters are only identity up to rounding, and FMA makes that
    // rounding audible to a bit-exact test. Swap in the exact identity when a
    // band is flat, and reset the state so the previous setting cannot bleed
    // into the pass-through.
    const auto lowFlat = std::abs (lowDb) < flatThresholdDb;
    const auto midFlat = std::abs (midDb) < flatThresholdDb;
    const auto highFlat = std::abs (highDb) < flatThresholdDb;

    const auto highPassCoefficients = hpfOn ? waives::dsp::highPass (sampleRate, (double) hpfHz, highPassQ)
                                            : waives::dsp::identity();
    const auto lowCoefficients = lowFlat ? waives::dsp::identity()
                                         : waives::dsp::lowShelf (sampleRate, lowShelfFrequency,
                                                                  (double) lowDb, shelfSlope);
    const auto midCoefficients = midFlat ? waives::dsp::identity()
                                         : waives::dsp::bell (sampleRate, (double) midHz,
                                                              (double) midDb, (double) midQ);
    const auto highCoefficients = highFlat ? waives::dsp::identity()
                                           : waives::dsp::highShelf (sampleRate, highShelfFrequency,
                                                                     (double) highDb, shelfSlope);

    for (size_t channel = 0; channel < highPassFilters.size(); ++channel)
    {
        highPassFilters[channel].setCoefficients (highPassCoefficients);
        lowShelfFilters[channel].setCoefficients (lowCoefficients);
        midFilters[channel].setCoefficients (midCoefficients);
        highShelfFilters[channel].setCoefficients (highCoefficients);

        if (resetState || ! hpfOn)
            highPassFilters[channel].reset();

        if (resetState || lowFlat)
            lowShelfFilters[channel].reset();

        if (resetState || midFlat)
            midFilters[channel].reset();

        if (resetState || highFlat)
            highShelfFilters[channel].reset();
    }
}

float MyFirstChannelStripAudioProcessor::computeTargetGainDb (float levelDb, float thresholdDb,
                                                              float ratio, float kneeDb) noexcept
{
    const auto over = levelDb - thresholdDb;
    const auto halfKnee = 0.5f * kneeDb;

    if (over <= -halfKnee)
        return 0.0f;

    const auto slope = 1.0f / ratio - 1.0f;

    if (over < halfKnee)
    {
        // Quadratic soft knee: the ratio bends in over the knee width.
        const auto intoKnee = over + halfKnee;
        return slope * intoKnee * intoKnee / (2.0f * kneeDb);
    }

    return slope * over;
}

//==============================================================================
void MyFirstChannelStripAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstChannelStripAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstChannelStripAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), (int) highPassFilters.size());
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    smoothedInputDb.setTargetValue (inputParameter->load());
    smoothedLowGainDb.setTargetValue (lowGainParameter->load());
    smoothedMidGainDb.setTargetValue (midGainParameter->load());
    smoothedHighGainDb.setTargetValue (highGainParameter->load());
    smoothedMakeupDb.setTargetValue (makeupParameter->load());
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio = juce::jmax (1.0f, ratioParameter->load());
    const auto kneeDb = juce::jmax (0.0f, kneeParameter->load());

    const auto attackSeconds = juce::jmax (0.0001f, attackParameter->load() * 0.001f);
    const auto releaseSeconds = juce::jmax (0.001f, releaseParameter->load() * 0.001f);
    const auto attackCoefficient = (float) std::exp (-1.0 / (attackSeconds * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSeconds * sampleRate));

    updateCoefficients (false);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % coefficientInterval == 0 && sample > 0)
            updateCoefficients (false);

        const auto inputGain = juce::Decibels::decibelsToGain (smoothedInputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        float peak = 0.0f;
        float dry[2] {};

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto drySample = buffer.getSample (channel, sample);
            dry[channel] = drySample;

            auto value = drySample * inputGain;
            value = highPassFilters[(size_t) channel].processSample (value);
            value = lowShelfFilters[(size_t) channel].processSample (value);
            value = midFilters[(size_t) channel].processSample (value);
            value = highShelfFilters[(size_t) channel].processSample (value);

            buffer.setSample (channel, sample, value);
            peak = juce::jmax (peak, std::abs (value));
        }

        // One detector for both channels keeps the stereo image put.
        const auto levelDb = juce::Decibels::gainToDecibels (peak, -100.0f);
        const auto targetGainDb = computeTargetGainDb (levelDb, thresholdDb, ratio, kneeDb);

        const auto coefficient = targetGainDb < currentGainReductionDb ? attackCoefficient
                                                                       : releaseCoefficient;
        currentGainReductionDb = coefficient * currentGainReductionDb
                                 + (1.0f - coefficient) * targetGainDb;

        waives::dsp::updatePeak (gainReductionPeakDb, -currentGainReductionDb);

        const auto compressorGain = juce::Decibels::decibelsToGain (currentGainReductionDb
                                                                    + smoothedMakeupDb.getNextValue());
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto gain = compressorGain * outputGain;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto processed = buffer.getSample (channel, sample) * gain;
            buffer.setSample (channel, sample, dry[channel] + wet * (processed - dry[channel]));
        }
    }
}

//==============================================================================
float MyFirstChannelStripAudioProcessor::readGainReductionDb() noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstChannelStripAudioProcessor::createEditor()
{
    return new MyFirstChannelStripAudioProcessorEditor (*this);
}

bool MyFirstChannelStripAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstChannelStripAudioProcessor::getName() const
{
    return "MyFirstChannelStrip";
}

bool MyFirstChannelStripAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstChannelStripAudioProcessor::producesMidi() const { return false; }
bool MyFirstChannelStripAudioProcessor::isMidiEffect() const { return false; }
double MyFirstChannelStripAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstChannelStripAudioProcessor::getNumPrograms() { return 1; }
int MyFirstChannelStripAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstChannelStripAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstChannelStripAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstChannelStripAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstChannelStripAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstChannelStripAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstChannelStripAudioProcessor();
}
