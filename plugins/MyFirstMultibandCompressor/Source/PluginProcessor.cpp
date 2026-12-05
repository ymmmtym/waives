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
    juce::String formatRatio (float ratio, int)     { return juce::String (ratio, 1) + ":1"; }
    juce::String formatHertz (float hertz, int)     { return juce::String (juce::roundToInt (hertz)) + " Hz"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding, not before: 999.99 ms would print as
        // "1000.0 ms", which parses back as 1000 ms and prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // The shortest ramp the smoothers allow; the parameter ranges start at
    // 0.1 ms and 10 ms, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Butterworth Q for each half of a fourth-order Linkwitz-Riley section.
    constexpr double linkwitzRileyQ = 0.7071067811865476;

    enum Band { bandLow = 0, bandMid = 1, bandHigh = 2 };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crossoverLow, versionHint }, "Low Crossover",
        makeLogRange (60.0f, 800.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crossoverHigh, versionHint }, "High Crossover",
        makeLogRange (800.0f, 8000.0f, 2000.0f), 2000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    const auto addThreshold = [&layout] (const char* id, const char* name, float value)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, value,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));
    };

    addThreshold (ParamIDs::thresholdLow,  "Low Threshold",  -20.0f);
    addThreshold (ParamIDs::thresholdMid,  "Mid Threshold",  -20.0f);
    addThreshold (ParamIDs::thresholdHigh, "High Threshold", -20.0f);

    const auto addRatio = [&layout] (const char* id, const char* name, float value)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { 1.0f, 20.0f, 0.1f }, value,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatRatio)));
    };

    addRatio (ParamIDs::ratioLow,  "Low Ratio",  2.0f);
    addRatio (ParamIDs::ratioMid,  "Mid Ratio",  2.0f);
    addRatio (ParamIDs::ratioHigh, "High Ratio", 2.0f);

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
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandCompressorAudioProcessor::MyFirstMultibandCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    crossoverLowParameter  = apvts.getRawParameterValue (ParamIDs::crossoverLow);
    crossoverHighParameter = apvts.getRawParameterValue (ParamIDs::crossoverHigh);
    thresholdLowParameter  = apvts.getRawParameterValue (ParamIDs::thresholdLow);
    thresholdMidParameter  = apvts.getRawParameterValue (ParamIDs::thresholdMid);
    thresholdHighParameter = apvts.getRawParameterValue (ParamIDs::thresholdHigh);
    ratioLowParameter      = apvts.getRawParameterValue (ParamIDs::ratioLow);
    ratioMidParameter      = apvts.getRawParameterValue (ParamIDs::ratioMid);
    ratioHighParameter     = apvts.getRawParameterValue (ParamIDs::ratioHigh);
    attackParameter        = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter       = apvts.getRawParameterValue (ParamIDs::release);
    outputParameter        = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandCompressorAudioProcessor::~MyFirstMultibandCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full output gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    const auto resetFilters = [] (auto& filters)
    {
        for (auto& channelFilters : filters)
            for (auto& filter : channelFilters)
                filter.reset();
    };

    resetFilters (lowBandFilter);
    resetFilters (lowAllPassFilter);
    resetFilters (midLowFilter);
    resetFilters (midHighFilter);
    resetFilters (highHighFilter);

    envelopeGain.fill (1.0f);
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);

    if (sampleRate > 0.0)
    {
        lastCrossoverLow  = (double) crossoverLowParameter->load();
        lastCrossoverHigh = juce::jmax (lastCrossoverLow * 1.05,
                                        (double) crossoverHighParameter->load());

        updateCrossoverCoefficients (sampleRate, lastCrossoverLow, lastCrossoverHigh);
    }
}

void MyFirstMultibandCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandCompressorAudioProcessor::updateCrossoverCoefficients (double sampleRate,
                                                                            double lowFrequency,
                                                                            double highFrequency)
{
    const auto lowPassLow   = waives::dsp::lowPass  (sampleRate, lowFrequency, linkwitzRileyQ);
    const auto highPassLow  = waives::dsp::highPass (sampleRate, lowFrequency, linkwitzRileyQ);
    const auto lowPassHigh  = waives::dsp::lowPass  (sampleRate, highFrequency, linkwitzRileyQ);
    const auto allPassHigh  = waives::dsp::allPass  (sampleRate, highFrequency, linkwitzRileyQ);
    const auto highPassHigh = waives::dsp::highPass (sampleRate, highFrequency, linkwitzRileyQ);

    for (size_t channel = 0; channel < lowBandFilter.size(); ++channel)
    {
        lowBandFilter[channel][0].setCoefficients (lowPassLow);
        lowBandFilter[channel][1].setCoefficients (lowPassLow);

        midLowFilter[channel][0].setCoefficients (highPassLow);
        midLowFilter[channel][1].setCoefficients (highPassLow);

        lowAllPassFilter[channel][0].setCoefficients (allPassHigh);

        midHighFilter[channel][0].setCoefficients (lowPassHigh);
        midHighFilter[channel][1].setCoefficients (lowPassHigh);

        highHighFilter[channel][0].setCoefficients (highPassHigh);
        highHighFilter[channel][1].setCoefficients (highPassHigh);
    }
}

//==============================================================================
void MyFirstMultibandCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                                bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), 2);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // Read each crossover once so a mid-block automation change cannot leave
    // the low and high corners from different parameter values.
    const auto lowFrequency  = (double) crossoverLowParameter->load();
    const auto highFrequency = juce::jmax (lowFrequency * 1.05,
                                           (double) crossoverHighParameter->load());

    if (std::abs (lowFrequency - lastCrossoverLow) > 0.01
        || std::abs (highFrequency - lastCrossoverHigh) > 0.01)
    {
        updateCrossoverCoefficients (sampleRate, lowFrequency, highFrequency);
        lastCrossoverLow  = lowFrequency;
        lastCrossoverHigh = highFrequency;
    }

    const std::array<float, 3> thresholds { thresholdLowParameter->load(),
                                            thresholdMidParameter->load(),
                                            thresholdHighParameter->load() };
    const std::array<float, 3> ratios { juce::jmax (1.0f, ratioLowParameter->load()),
                                        juce::jmax (1.0f, ratioMidParameter->load()),
                                        juce::jmax (1.0f, ratioHighParameter->load()) };
    const std::array<float, 3> slopes { 1.0f - 1.0f / ratios[0],
                                        1.0f - 1.0f / ratios[1],
                                        1.0f - 1.0f / ratios[2] };

    const auto attackSec  = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // One-pole coefficients for the detector's two time constants. They are
    // recalculated per block, never per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        std::array<std::array<float, 2>, 3> bands {};

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);

            auto low = input;
            low = lowBandFilter[(size_t) channel][0].processSample (low);
            low = lowBandFilter[(size_t) channel][1].processSample (low);
            low = lowAllPassFilter[(size_t) channel][0].processSample (low);

            auto midLow = input;
            midLow = midLowFilter[(size_t) channel][0].processSample (midLow);
            midLow = midLowFilter[(size_t) channel][1].processSample (midLow);

            auto mid = midLow;
            mid = midHighFilter[(size_t) channel][0].processSample (mid);
            mid = midHighFilter[(size_t) channel][1].processSample (mid);

            auto high = midLow;
            high = highHighFilter[(size_t) channel][0].processSample (high);
            high = highHighFilter[(size_t) channel][1].processSample (high);

            bands[bandLow][(size_t) channel]  = low;
            bands[bandMid][(size_t) channel]  = mid;
            bands[bandHigh][(size_t) channel] = high;
        }

        for (int band = 0; band < 3; ++band)
        {
            float detector = 0.0f;

            for (int channel = 0; channel < numChannels; ++channel)
                detector = juce::jmax (detector, std::abs (bands[(size_t) band][(size_t) channel]));

            const auto levelDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb);
            const auto over = levelDb - thresholds[(size_t) band];

            const auto targetGain = over > 0.0f
                                        ? juce::Decibels::decibelsToGain (-over * slopes[(size_t) band])
                                        : 1.0f;

            auto& envelope = envelopeGain[(size_t) band];
            const auto coefficient = targetGain < envelope ? attackCoefficient : releaseCoefficient;
            envelope = coefficient * envelope + (1.0f - coefficient) * targetGain;
        }

        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            const auto wetSample = (bands[bandLow][(size_t) channel] * envelopeGain[bandLow]
                                    + bands[bandMid][(size_t) channel] * envelopeGain[bandMid]
                                    + bands[bandHigh][(size_t) channel] * envelopeGain[bandHigh]) * outputGain;

            // The crossover sum is an all-pass, not a pure delay, so a partial
            // mix blends two different phase responses. That is why the plugin
            // reports zero latency instead of delaying the dry path.
            buffer.setSample (channel, sample, wetSample * wet + dry * (1.0f - wet));
        }

        for (const auto envelope : envelopeGain)
            peakReductionDb = juce::jmax (peakReductionDb,
                                          -juce::Decibels::gainToDecibels (envelope, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstMultibandCompressorAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandCompressorAudioProcessor::createEditor()
{
    return new MyFirstMultibandCompressorAudioProcessorEditor (*this);
}

bool MyFirstMultibandCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandCompressorAudioProcessor::getName() const
{
    return "MyFirstMultibandCompressor";
}

bool MyFirstMultibandCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMultibandCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMultibandCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandCompressorAudioProcessor();
}
