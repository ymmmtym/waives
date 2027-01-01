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
    // stable, so every parameter formats itself. The unit is chosen after
    // rounding, otherwise 999.96 Hz prints as "1000.0 Hz" and parses back to
    // "1000 Hz".
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        const auto rounded = std::round (hertz * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded, 0) + " Hz";

        return juce::String (rounded, 1) + " Hz";
    }

    float parseHertz (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatPercent (float percent, int)
    {
        return juce::String (std::round (percent), 0) + " %";
    }

    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // "ms" has to be chosen after rounding: 999.99 ms would print as
        // "1000.0 ms", which parses back as 1000 ms and then prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    // Band centres are fixed by the design: four overlapping bells at 1.2 Q
    // cover the spectrum without leaving holes between neighbours.
    constexpr float bandQ = 1.2f;

    // Below this the band is treated as untouched. Swapping in identity
    // coefficients keeps an un-triggered band bit-exact.
    constexpr float minimumReductionDb = 0.05f;

    // Coefficients are refreshed on this grid; between refreshes the bells keep
    // the values they had, so no trig runs per sample.
    constexpr int coefficientBlock = 32;

    constexpr float silenceFloorDb = -120.0f;
    constexpr float minimumTimeSeconds = 1.0e-4f;

    struct BandSpec
    {
        const char* frequencyID;
        const char* depthID;
        const char* name;
        float minHz;
        float maxHz;
        float defaultHz;
    };

    constexpr BandSpec bandSpecs[ParamIDs::numBands] = {
        { ParamIDs::bandFrequency[0], ParamIDs::bandDepth[0], "Low",      40.0f,   400.0f,  120.0f },
        { ParamIDs::bandFrequency[1], ParamIDs::bandDepth[1], "Low-mid",  150.0f,  2000.0f, 500.0f },
        { ParamIDs::bandFrequency[2], ParamIDs::bandDepth[2], "High-mid", 800.0f,  8000.0f, 2000.0f },
        { ParamIDs::bandFrequency[3], ParamIDs::bandDepth[3], "High",     3000.0f, 16000.0f, 6000.0f },
    };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCarveEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    for (const auto& spec : bandSpecs)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { spec.frequencyID, versionHint },
            juce::String (spec.name) + " Freq",
            makeLogRange (spec.minHz, spec.maxHz, spec.defaultHz), spec.defaultHz,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatHertz)
                .withValueFromStringFunction (parseHertz)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { spec.depthID, versionHint },
            juce::String (spec.name) + " Depth",
            juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 8.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));
    }

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 200.0f, 10.0f), 8.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 2000.0f, 200.0f), 180.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstCarveEQAudioProcessor::MyFirstCarveEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                          // Optional key input. Disabled by default so a track
                          // that never wires a sidechain still loads.
                          .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)
                          .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        bandFrequencyParameters[(size_t) band] = apvts.getRawParameterValue (ParamIDs::bandFrequency[band]);
        bandDepthParameters[(size_t) band]     = apvts.getRawParameterValue (ParamIDs::bandDepth[band]);
    }

    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstCarveEQAudioProcessor::~MyFirstCarveEQAudioProcessor() = default;

//==============================================================================
void MyFirstCarveEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getMainBusNumInputChannels(), getMainBusNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutput.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged, a half mix or a trim must start
    // where it was saved instead of ramping in from the defaults.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutput.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        auto& state = bands[(size_t) band];

        state.frequency.reset (sampleRate, rampSeconds);
        state.frequency.setCurrentAndTargetValue (bandFrequencyParameters[(size_t) band]->load());
        state.reductionDb = 0.0f;
        state.engaged = false;

        for (auto& filter : state.detector)
            filter.reset();

        for (auto& filter : state.bell)
        {
            filter.setCoefficients (waives::dsp::identity());
            filter.reset();
        }

        reductionPeakDb[(size_t) band].store (0.0f, std::memory_order_relaxed);
    }
}

void MyFirstCarveEQAudioProcessor::releaseResources()
{
}

bool MyFirstCarveEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    if (input != output)
        return false;

    if (input != juce::AudioChannelSet::mono() && input != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto& sidechain = layouts.inputBuses[1];

        if (! sidechain.isDisabled()
            && sidechain != juce::AudioChannelSet::mono()
            && sidechain != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

//==============================================================================
void MyFirstCarveEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstCarveEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstCarveEQAudioProcessor::updateBandCoefficients (Band& band, float frequencyHz,
                                                           double sampleRate)
{
    const auto detectorCoefficients = waives::dsp::bandPass (sampleRate, frequencyHz, bandQ);

    for (auto& filter : band.detector)
        filter.setCoefficients (detectorCoefficients);

    if (band.reductionDb < minimumReductionDb)
    {
        // Identity coefficients *and* cleared state: the band then passes the
        // signal through bit-exactly, which is what makes "nothing triggered"
        // indistinguishable from the input.
        for (auto& filter : band.bell)
        {
            filter.setCoefficients (waives::dsp::identity());
            filter.reset();
        }

        band.engaged = false;
        return;
    }

    const auto bellCoefficients = waives::dsp::bell (sampleRate, frequencyHz,
                                                     -(double) band.reductionDb, bandQ);

    for (auto& filter : band.bell)
        filter.setCoefficients (bellCoefficients);

    band.engaged = true;
}

void MyFirstCarveEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto outputChannels = juce::jmin (getMainBusNumOutputChannels(), buffer.getNumChannels());

    if (numSamples <= 0 || outputChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // The sidechain bus is only usable when the host enabled it *and* the block
    // really carries its channels. Otherwise the main input is the key, which
    // keeps a plugin without a wired sidechain useful as a self-dynamic EQ.
    auto* sidechainBus = getBus (true, 1);
    const auto mainInputs = getMainBusNumInputChannels();
    const auto totalInputs = getTotalNumInputChannels();

    const bool hasSidechain = sidechainBus != nullptr
                              && sidechainBus->isEnabled()
                              && sidechainBus->getNumberOfChannels() > 0
                              && totalInputs > mainInputs
                              && totalInputs <= buffer.getNumChannels();

    juce::AudioBuffer<float> sidechainBuffer;

    if (hasSidechain)
        sidechainBuffer = getBusBuffer (buffer, true, 1);

    usingSidechain.store (hasSidechain, std::memory_order_relaxed);

    const auto keyChannels = juce::jmin (2, hasSidechain ? sidechainBuffer.getNumChannels()
                                                         : outputChannels);

    const auto thresholdDb = thresholdParameter->load();
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    // One-pole coefficients for the two time constants, recalculated per block
    // rather than per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));

    std::array<float, ParamIDs::numBands> depthDb {};
    std::array<float, ParamIDs::numBands> peakReductionDb {};

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        depthDb[(size_t) band] = juce::jmax (0.0f, bandDepthParameters[(size_t) band]->load());
        bands[(size_t) band].frequency.setTargetValue (bandFrequencyParameters[(size_t) band]->load());
    }

    for (int start = 0; start < numSamples; start += coefficientBlock)
    {
        const auto length = juce::jmin (coefficientBlock, numSamples - start);

        for (int band = 0; band < ParamIDs::numBands; ++band)
        {
            auto& state = bands[(size_t) band];

            // skip() returns the smoothed value at the end of the sub-block, so
            // the coefficients always match the frequency the samples will see.
            const auto frequency = state.frequency.skip (length);

            updateBandCoefficients (state, frequency, sampleRate);
        }

        for (int offset = 0; offset < length; ++offset)
        {
            const auto sample = start + offset;

            // The key is captured before anything is written back: in the
            // no-sidechain fallback this keeps the detector on the dry input,
            // so a carve can never feed back on itself.
            std::array<float, 2> keySample {};

            for (int channel = 0; channel < keyChannels; ++channel)
                keySample[(size_t) channel] = hasSidechain ? sidechainBuffer.getSample (channel, sample)
                                                           : buffer.getSample (channel, sample);

            for (int band = 0; band < ParamIDs::numBands; ++band)
            {
                auto& state = bands[(size_t) band];

                // Stereo-linked detector: the loudest key channel decides, so
                // the carve never pulls the image to one side.
                float detector = 0.0f;

                for (int channel = 0; channel < keyChannels; ++channel)
                {
                    const auto bandSample = state.detector[(size_t) juce::jmin (channel, 1)]
                                                .processSample (keySample[(size_t) channel]);
                    detector = juce::jmax (detector, std::abs (bandSample));
                }

                const auto overDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb) - thresholdDb;
                const auto target = juce::jlimit (0.0f, depthDb[(size_t) band], overDb);

                auto& reduction = state.reductionDb;

                if (target > reduction)
                    reduction = attackCoefficient * reduction + (1.0f - attackCoefficient) * target;
                else
                    reduction = releaseCoefficient * reduction + (1.0f - releaseCoefficient) * target;

                peakReductionDb[(size_t) band] = juce::jmax (peakReductionDb[(size_t) band], reduction);
            }

            const auto wet = smoothedWet.getNextValue();
            const auto mix = smoothedMix.getNextValue();
            const auto gain = smoothedOutput.getNextValue();
            const auto carve = mix * wet;

            for (int channel = 0; channel < outputChannels; ++channel)
            {
                const auto dry = buffer.getSample (channel, sample);
                auto carved = dry;

                for (auto& state : bands)
                {
                    if (state.engaged)
                        carved = state.bell[(size_t) juce::jmin (channel, 1)].processSample (carved);
                }

                buffer.setSample (channel, sample, (dry + (carved - dry) * carve) * gain);
            }
        }
    }

    for (int band = 0; band < ParamIDs::numBands; ++band)
        waives::dsp::updatePeak (reductionPeakDb[(size_t) band], peakReductionDb[(size_t) band]);
}

float MyFirstCarveEQAudioProcessor::getBandReductionDb (int band) const noexcept
{
    if (band < 0 || band >= ParamIDs::numBands)
        return 0.0f;

    return reductionPeakDb[(size_t) band].exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCarveEQAudioProcessor::createEditor()
{
    return new MyFirstCarveEQAudioProcessorEditor (*this);
}

bool MyFirstCarveEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCarveEQAudioProcessor::getName() const
{
    return "MyFirstCarveEQ";
}

bool MyFirstCarveEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCarveEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstCarveEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstCarveEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCarveEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCarveEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCarveEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCarveEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCarveEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCarveEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCarveEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCarveEQAudioProcessor();
}
