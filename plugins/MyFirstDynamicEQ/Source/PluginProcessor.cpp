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
    juce::String formatHertz (float hertz, int)
    {
        return hertz >= 1000.0f ? juce::String (hertz / 1000.0f, 2) + " kHz"
                                : juce::String (hertz, 1) + " Hz";
    }
    juce::String formatQ (float q, int)             { return juce::String (q, 2); }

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

    // formatHertz prints a "k" prefix above 1 kHz, so the parser has to undo it
    // or "1.00 kHz" would read back as 1 Hz.
    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    // Below this the detector is treated as silence rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // The shortest ramp the smoothers allow; the parameter ranges start at
    // 0.1 ms and 10 ms, so this only guards a zero sample rate.
    constexpr float minimumTimeSeconds = 1.0e-4f;

    // Retuning the bell every sample would be wasted work and every block would
    // still be too coarse: 32 samples is about 0.7 ms at 48 kHz.
    constexpr int retuneInterval = 32;

    // A reduction this small is inaudible, so the bell is switched out entirely
    // (and its state cleared) rather than filtering by a negligible amount.
    constexpr float reductionFloorDb = 0.05f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDynamicEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 20000.0f, 1000.0f), 1000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::q, versionHint }, "Q",
        makeLogRange (0.3f, 10.0f, 1.0f), 1.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -24.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::NormalisableRange<float> { 1.0f, 20.0f, 0.1f }, 4.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRatio)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (0.1f, 100.0f, 10.0f), 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::range, versionHint }, "Range",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 12.0f,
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

MyFirstDynamicEQAudioProcessor::MyFirstDynamicEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    qParameter         = apvts.getRawParameterValue (ParamIDs::q);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    rangeParameter     = apvts.getRawParameterValue (ParamIDs::range);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDynamicEQAudioProcessor::~MyFirstDynamicEQAudioProcessor() = default;

//==============================================================================
void MyFirstDynamicEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto& filter : detectorFilters)
        filter.reset();

    for (auto& filter : bellFilters)
        filter.reset();

    bellActive = false;
    detectorEnvelope = 0.0f;

    smoothedWet.reset (sampleRate, 0.02);
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstDynamicEQAudioProcessor::releaseResources()
{
}

bool MyFirstDynamicEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDynamicEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDynamicEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDynamicEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto frequency  = frequencyParameter->load();
    const auto q          = juce::jmax (0.05f, qParameter->load());
    const auto thresholdDb = thresholdParameter->load();
    const auto ratio      = juce::jmax (1.0f, ratioParameter->load());
    const auto attackSec  = juce::jmax (minimumTimeSeconds, attackParameter->load() * 0.001f);
    const auto releaseSec = juce::jmax (minimumTimeSeconds, releaseParameter->load() * 0.001f);
    const auto rangeDb    = juce::jmax (0.0f, rangeParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;
    smoothedWet.setTargetValue (wetTarget);

    const auto detectorCoefficients = waives::dsp::bandPass (sampleRate, frequency, q);

    for (int channel = 0; channel < numChannels; ++channel)
        detectorFilters[(size_t) channel].setCoefficients (detectorCoefficients);

    // One-pole coefficients for the detector's two time constants, calculated
    // once per block rather than per sample.
    const auto attackCoefficient  = (float) std::exp (-1.0 / (attackSec * sampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / (releaseSec * sampleRate));
    const auto slope = 1.0f - 1.0f / ratio;

    float currentReductionDb = 0.0f;
    int retuneCountdown = 0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (retuneCountdown == 0)
        {
            const auto levelDb = juce::Decibels::gainToDecibels (detectorEnvelope, silenceFloorDb);
            const auto over = levelDb - thresholdDb;

            currentReductionDb = over > 0.0f ? juce::jmin (over * slope, rangeDb) : 0.0f;

            if (currentReductionDb >= reductionFloorDb)
            {
                const auto bellCoefficients = waives::dsp::bell (sampleRate, frequency,
                                                                 -currentReductionDb, q);

                for (int channel = 0; channel < numChannels; ++channel)
                    bellFilters[(size_t) channel].setCoefficients (bellCoefficients);

                bellActive = true;
            }
            else if (bellActive)
            {
                // Leaving the bell in place at unity would keep the last state
                // around and smear the next sample, so clear it on the way out.
                for (auto& filter : bellFilters)
                    filter.reset();

                bellActive = false;
            }

            waives::dsp::updatePeak (gainReductionPeakDb, currentReductionDb);
            retuneCountdown = retuneInterval;
        }

        --retuneCountdown;

        // Stereo-linked detector: the loudest channel decides the reduction,
        // so a transient on one side does not shift the image.
        float detector = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto band = detectorFilters[(size_t) channel].processSample (
                buffer.getSample (channel, sample));
            detector = juce::jmax (detector, std::abs (band));
        }

        const auto envelopeCoefficient = detector > detectorEnvelope ? attackCoefficient
                                                                     : releaseCoefficient;
        detectorEnvelope = envelopeCoefficient * detectorEnvelope
                           + (1.0f - envelopeCoefficient) * detector;

        const auto wetAmount = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wet = bellActive ? bellFilters[(size_t) channel].processSample (dry) : dry;

            // The dry side is sample-aligned: a bell filter adds no latency.
            buffer.setSample (channel, sample, dry + (wet - dry) * wetAmount);
        }
    }
}

float MyFirstDynamicEQAudioProcessor::getGainReductionDb() const noexcept
{
    return gainReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDynamicEQAudioProcessor::createEditor()
{
    return new MyFirstDynamicEQAudioProcessorEditor (*this);
}

bool MyFirstDynamicEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDynamicEQAudioProcessor::getName() const
{
    return "MyFirstDynamicEQ";
}

bool MyFirstDynamicEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDynamicEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstDynamicEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDynamicEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDynamicEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDynamicEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDynamicEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDynamicEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDynamicEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDynamicEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDynamicEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDynamicEQAudioProcessor();
}
