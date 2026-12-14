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

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // The shortest ramp the smoothers allow; the parameter ranges start at
    // 0.1 ms and 50 ms, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // An opto cell has a broad, fixed knee. Keeping it out of the parameter
    // list is what makes the control set feel like a leveling amplifier.
    constexpr float kneeDb = 6.0f;

    // Emphasis boosts the sidechain by up to 12 dB above 1.5 kHz.
    constexpr float emphasisMaxDb = 12.0f;
    constexpr double emphasisFrequency = 1500.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstOptoCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Peak Reduction",
        juce::NormalisableRange<float> { -40.0f, 0.0f, 0.1f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 10.0f, 0.1f }, 3.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 50.0f, 10.0f), 10.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (50.0f, 2000.0f, 300.0f), 300.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::emphasis, versionHint }, "Emphasis",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::makeup, versionHint }, "Makeup",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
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

MyFirstOptoCompressorAudioProcessor::MyFirstOptoCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    emphasisParameter  = apvts.getRawParameterValue (ParamIDs::emphasis);
    makeupParameter    = apvts.getRawParameterValue (ParamIDs::makeup);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstOptoCompressorAudioProcessor::~MyFirstOptoCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstOptoCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedMakeupGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedMakeupGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (makeupParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from full makeup gain.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    for (auto& filter : emphasisFilters)
    {
        filter.setCoefficients (waives::dsp::identity());
        filter.reset();
    }

    envelopeGain = 1.0f;
    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstOptoCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstOptoCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstOptoCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstOptoCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstOptoCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto ratio       = juce::jmax (1.0f, ratioParameter->load());
    const auto attackSec   = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec  = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto emphasisDb  = emphasisParameter->load() * 0.01f * emphasisMaxDb;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedMakeupGain.setTargetValue (juce::Decibels::decibelsToGain (makeupParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    // Emphasis is recalculated once per block; the detector itself runs per
    // sample. With 0 % the shelf is the exact identity, so the sidechain is
    // transparent and the filter state is cleared.
    if (emphasisDb > 0.01f)
    {
        const auto coefficients = waives::dsp::highShelf (sampleRate, emphasisFrequency,
                                                         emphasisDb, 0.9);

        for (auto& filter : emphasisFilters)
            filter.setCoefficients (coefficients);
    }
    else
    {
        for (auto& filter : emphasisFilters)
        {
            filter.setCoefficients (waives::dsp::identity());
            filter.reset();
        }
    }

    // Program-dependent release: a deeply compressed signal releases more
    // slowly than a lightly compressed one, which is the opto cell's character.
    const auto blockReductionDb = -juce::Decibels::gainToDecibels (envelopeGain, silenceFloorDb);
    const auto effectiveReleaseSec = releaseSec
                                     * (1.0f + juce::jlimit (0.0f, 3.0f,
                                                            blockReductionDb / 6.0f));

    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (effectiveReleaseSec * sampleRate));
    const auto slope = 1.0f - 1.0f / ratio;

    const auto filteredChannels = juce::jmin (numChannels, 2);

    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        // Stereo-linked detector: the loudest channel drives both, so the
        // image does not shift when only one side is loud.
        float detector = 0.0f;

        for (int channel = 0; channel < filteredChannels; ++channel)
            detector = juce::jmax (detector,
                                   std::abs (emphasisFilters[(size_t) channel].processSample (
                                       buffer.getSample (channel, sample))));

        for (int channel = filteredChannels; channel < numChannels; ++channel)
            detector = juce::jmax (detector, std::abs (buffer.getSample (channel, sample)));

        const auto levelDb = juce::Decibels::gainToDecibels (detector, silenceFloorDb);
        const auto over = levelDb - thresholdDb;

        float reductionDb = 0.0f;

        if (2.0f * over < -kneeDb)
            reductionDb = 0.0f;
        else if (2.0f * std::abs (over) <= kneeDb)
        {
            // Quadratic soft knee: the slope eases in over the knee width.
            const auto kneePosition = over + kneeDb * 0.5f;
            reductionDb = -slope * kneePosition * kneePosition / (2.0f * kneeDb);
        }
        else
            reductionDb = -slope * over;

        const auto targetGain = juce::Decibels::decibelsToGain (reductionDb);
        const auto coefficient = targetGain < envelopeGain ? attackCoefficient : releaseCoefficient;
        envelopeGain = coefficient * envelopeGain + (1.0f - coefficient) * targetGain;

        const auto makeupGain = smoothedMakeupGain.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        // The dry side is added back sample-aligned: the compressor reports no
        // latency, so mix and bypass need no delay line.
        const auto gain = envelopeGain * makeupGain * wet + (1.0f - wet);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.setSample (channel, sample, buffer.getSample (channel, sample) * gain);

        peakReductionDb = juce::jmax (peakReductionDb,
                                      -juce::Decibels::gainToDecibels (envelopeGain, silenceFloorDb));
    }

    waives::dsp::updatePeak (gainReductionPeakDb, peakReductionDb);
}

float MyFirstOptoCompressorAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstOptoCompressorAudioProcessor::createEditor()
{
    return new MyFirstOptoCompressorAudioProcessorEditor (*this);
}

bool MyFirstOptoCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstOptoCompressorAudioProcessor::getName() const
{
    return "MyFirstOptoCompressor";
}

bool MyFirstOptoCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstOptoCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstOptoCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstOptoCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstOptoCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstOptoCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstOptoCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstOptoCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstOptoCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstOptoCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstOptoCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstOptoCompressorAudioProcessor();
}
