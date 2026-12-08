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

    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    juce::String formatPercent (float percent, int) { return juce::String (juce::roundToInt (percent)) + " %"; }

    juce::String formatHertz (float hertz, int)
    {
        return juce::roundToInt (hertz) >= 1000
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (juce::roundToInt (hertz)) + " Hz";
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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::roundToInt (milliseconds) >= 1000
                   ? juce::String (milliseconds / 1000.0f, 2) + " s"
                   : juce::String (juce::roundToInt (milliseconds)) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();

        // Check "ms" first: every millisecond string also ends in "s".
        if (trimmed.endsWithIgnoreCase ("ms"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("s"))
            return trimmed.dropLastCharacters (1).getFloatValue() * 1000.0f;

        return trimmed.getFloatValue();
    }

    // Retuning costs three exponentials, so it runs every 32 samples rather
    // than per sample.
    constexpr int coefficientInterval = 32;

    // Partials relative to the tuned frequency: fundamental, octave, twelfth.
    constexpr std::array<float, MyFirstResonatorAudioProcessor::numPartials> partialRatios {
        1.0f, 2.0f, 3.0f
    };

    // -60 dB over the decay time: g = 10^(-3 / (decaySeconds * frequency)).
    constexpr double sixtyDecibels = 6.907755278982137;

    // A loop gain at or above one would never stop ringing.
    constexpr double maximumFeedback = 0.995;

    constexpr float wetScale = 0.5f;

    constexpr double dcBlockFrequency = 20.0;
    constexpr double butterworthQ = 0.7071067811865476;

    constexpr double minimumTune = 40.0;
    constexpr double maximumTune = 2000.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstResonatorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tune, versionHint }, "Tune",
        makeLogRange (40.0f, 2000.0f, 220.0f), 220.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (20.0f, 2000.0f, 300.0f), 400.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::brightness, versionHint }, "Brightness",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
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

MyFirstResonatorAudioProcessor::MyFirstResonatorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    tuneParameter       = apvts.getRawParameterValue (ParamIDs::tune);
    decayParameter      = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter    = apvts.getRawParameterValue (ParamIDs::damping);
    brightnessParameter = apvts.getRawParameterValue (ParamIDs::brightness);
    mixParameter        = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter     = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstResonatorAudioProcessor::~MyFirstResonatorAudioProcessor() = default;

//==============================================================================
void MyFirstResonatorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);

    smoothedOutput.reset (sampleRate, 0.02);
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    smoothedBypass.reset (sampleRate, 0.02);
    smoothedBypass.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 1.0f : 0.0f);

    // The lowest tuned partial sets the longest delay the line ever needs.
    const auto capacity = (int) (sampleRate / minimumTune) + 8;

    for (auto& channelResonators : resonators)
        for (auto& resonator : channelResonators)
            resonator.line.prepare (1, capacity);

    const auto dcBlock = waives::dsp::highPass (sampleRate, dcBlockFrequency, butterworthQ);

    for (auto& blocker : dcBlockers)
        blocker.setCoefficients (dcBlock);

    tunedFrequency  = -1.0f;
    tunedDecay      = -1.0f;
    tunedDamping    = -1.0f;
    tunedBrightness = -1.0f;

    resetResonators();
    applyTuning (tuneParameter->load(), decayParameter->load(), dampingParameter->load(),
                 brightnessParameter->load());
}

void MyFirstResonatorAudioProcessor::releaseResources()
{
}

bool MyFirstResonatorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstResonatorAudioProcessor::resetResonators() noexcept
{
    for (auto& channelResonators : resonators)
    {
        for (auto& resonator : channelResonators)
        {
            resonator.line.reset();
            resonator.dampingState = 0.0f;
        }
    }

    for (auto& blocker : dcBlockers)
        blocker.reset();
}

void MyFirstResonatorAudioProcessor::applyTuning (float tuneHz, float decayMs,
                                                  float dampingPercent,
                                                  float brightnessPercent) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    if (std::abs (tuneHz - tunedFrequency) <= 0.01f * juce::jmax (1.0f, tunedFrequency)
        && std::abs (decayMs - tunedDecay) <= 0.01f * juce::jmax (1.0f, tunedDecay)
        && std::abs (dampingPercent - tunedDamping) <= 0.01f * juce::jmax (1.0f, tunedDamping)
        && std::abs (brightnessPercent - tunedBrightness) <= 0.01f * juce::jmax (1.0f, tunedBrightness))
        return;

    tunedFrequency  = tuneHz;
    tunedDecay      = decayMs;
    tunedDamping    = dampingPercent;
    tunedBrightness = brightnessPercent;

    const auto decaySeconds = juce::jmax (0.001, (double) decayMs * 0.001);
    const auto brightness  = juce::jlimit (0.0f, 1.0f, brightnessPercent * 0.01f);

    partialGain = { 1.0f, brightness, brightness * 0.6f };

    // A coefficient near one is a slow one-pole low-pass in the feedback path.
    dampingCoefficient = (float) (0.85 * juce::jlimit (0.0, 1.0, (double) dampingPercent * 0.01));

    for (int partial = 0; partial < numPartials; ++partial)
    {
        const auto frequency = juce::jlimit (minimumTune,
                                             maximumTune * (double) partialRatios[(size_t) partial],
                                             (double) tuneHz * (double) partialRatios[(size_t) partial]);

        delaySamples[(size_t) partial] = (float) (sampleRate / frequency);

        const auto gain = std::exp (-sixtyDecibels / (decaySeconds * frequency));
        feedbackGain[(size_t) partial] = (float) juce::jlimit (0.0, maximumFeedback, gain);
    }
}

//==============================================================================
void MyFirstResonatorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstResonatorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstResonatorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto tune    = tuneParameter->load();
    const auto decay   = decayParameter->load();
    const auto damping = dampingParameter->load();
    const auto brightness = brightnessParameter->load();

    if (std::abs (tune - tunedFrequency) > 0.01f * juce::jmax (1.0f, tunedFrequency)
        || std::abs (decay - tunedDecay) > 0.01f * juce::jmax (1.0f, tunedDecay)
        || std::abs (damping - tunedDamping) > 0.01f * juce::jmax (1.0f, tunedDamping)
        || std::abs (brightness - tunedBrightness) > 0.01f * juce::jmax (1.0f, tunedBrightness))
        applyTuning (tune, decay, damping, brightness);

    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedBypass.setTargetValue (bypassed ? 1.0f : 0.0f);

    const auto processedChannels = juce::jmin (numChannels, (int) resonators.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % coefficientInterval == 0)
            applyTuning (tune, decay, damping, brightness);

        const auto mix       = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();
        const auto bypassMix = smoothedBypass.getNextValue();

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry   = buffer.getSample (channel, sample);
            const auto input = dcBlockers[index].processSample (dry);

            auto wet = 0.0f;

            for (int partial = 0; partial < numPartials; ++partial)
            {
                auto& resonator = resonators[index][(size_t) partial];
                const auto gain = feedbackGain[(size_t) partial];

                const auto delayed = resonator.line.read (0, delaySamples[(size_t) partial]);
                resonator.dampingState += (1.0f - dampingCoefficient)
                                          * (delayed - resonator.dampingState);

                const auto resonated = input + gain * resonator.dampingState;

                resonator.line.write (0, resonated);
                resonator.line.advance();

                // (1 - gain) removes the 1 / (1 - gain) resonance boost, so the
                // wet level tracks the input instead of the decay setting.
                wet += (1.0f - gain) * partialGain[(size_t) partial] * resonated;
            }

            wet *= wetScale * outputGain;

            const auto blended = dry + mix * (wet - dry);
            buffer.setSample (channel, sample, blended + bypassMix * (dry - blended));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstResonatorAudioProcessor::createEditor()
{
    return new MyFirstResonatorAudioProcessorEditor (*this);
}

bool MyFirstResonatorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstResonatorAudioProcessor::getName() const
{
    return "MyFirstResonator";
}

bool MyFirstResonatorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstResonatorAudioProcessor::producesMidi() const { return false; }
bool MyFirstResonatorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstResonatorAudioProcessor::getTailLengthSeconds() const { return 2.0; }

//==============================================================================
int MyFirstResonatorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstResonatorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstResonatorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstResonatorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstResonatorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstResonatorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstResonatorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstResonatorAudioProcessor();
}
