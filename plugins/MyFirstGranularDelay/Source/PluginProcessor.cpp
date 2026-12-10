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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding: 999.99 ms would print as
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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatDensity (float grainsPerSecond, int)
    {
        return juce::String (grainsPerSecond, 1) + " gr/s";
    }

    float parseDensity (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatSemitones (float semitones, int)
    {
        return juce::String (semitones, 2) + " st";
    }

    float parseSemitones (const juce::String& text) { return text.trim().getFloatValue(); }

    // The longest values the parameters can reach; the ring buffer is sized
    // from these so moving a knob never reallocates on the audio thread.
    constexpr float maximumPositionSeconds = 2.0f;
    constexpr float maximumSizeSeconds     = 0.5f;
    constexpr float maximumSpraySeconds    = 0.2f;
    constexpr float maximumPitchRatio      = 2.0f;
    constexpr float minimumPositionSamples = 8.0f;
    constexpr float minimumGrainSamples    = 16.0f;

    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGranularDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::position, versionHint }, "Position",
        makeLogRange (10.0f, 2000.0f, 300.0f), 250.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Grain Size",
        makeLogRange (10.0f, 500.0f, 90.0f), 90.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::density, versionHint }, "Density",
        juce::NormalisableRange<float> { 1.0f, 40.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDensity)
            .withValueFromStringFunction (parseDensity)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spray, versionHint }, "Spray",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::pitch, versionHint }, "Pitch",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatSemitones)
            .withValueFromStringFunction (parseSemitones)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { 0.0f, 50.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstGranularDelayAudioProcessor::MyFirstGranularDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    positionParameter = apvts.getRawParameterValue (ParamIDs::position);
    sizeParameter     = apvts.getRawParameterValue (ParamIDs::size);
    densityParameter  = apvts.getRawParameterValue (ParamIDs::density);
    sprayParameter    = apvts.getRawParameterValue (ParamIDs::spray);
    pitchParameter    = apvts.getRawParameterValue (ParamIDs::pitch);
    spreadParameter   = apvts.getRawParameterValue (ParamIDs::spread);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstGranularDelayAudioProcessor::~MyFirstGranularDelayAudioProcessor() = default;

//==============================================================================
void MyFirstGranularDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // Room for the longest position plus the longest grain at the highest
    // playback rate, which is the furthest behind the write head a grain reads.
    const auto capacity = (int) std::ceil (sampleRate * (double) (maximumPositionSeconds
                                                                   + maximumSizeSeconds * maximumPitchRatio
                                                                   + maximumSpraySeconds + 0.1f)) + 8;

    delayLine.prepare (2, capacity);
    delayLine.reset();

    for (auto& grain : grains)
        grain = Grain {};

    noise[0].seed (0x1f123bb5u);
    noise[1].seed (0x2c9e7a11u);

    for (size_t index = 0; index < windowTable.size(); ++index)
    {
        const auto phase = (float) index / (float) (windowTable.size() - 1);
        windowTable[index] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * phase);
    }

    // Trigger on the first sample so the cloud starts without a silent gap.
    grainClock = (float) (sampleRate / (double) juce::jmax (0.5f, densityParameter->load()));

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstGranularDelayAudioProcessor::releaseResources()
{
}

bool MyFirstGranularDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstGranularDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstGranularDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstGranularDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto capacity = (float) delayLine.getCapacity();
    const auto sampleRateF = (float) sampleRate;

    const auto positionSamples = juce::jlimit (minimumPositionSamples, capacity - 4.0f,
                                               positionParameter->load() * 0.001f * sampleRateF);
    const auto grainLengthSamples = juce::jlimit (minimumGrainSamples, capacity - 4.0f,
                                                  sizeParameter->load() * 0.001f * sampleRateF);
    const auto ratio = std::pow (2.0f, pitchParameter->load() / 12.0f);
    const auto spraySamples  = sprayParameter->load() * 0.001f * sampleRateF;
    const auto spreadSamples = spreadParameter->load() * 0.001f * sampleRateF;
    const auto feedbackGain = juce::jlimit (0.0f, 0.9f, feedbackParameter->load() * 0.01f);

    const auto density = juce::jmax (0.5f, densityParameter->load());
    const auto interval = sampleRateF / density;

    // Grains overlap when density x size > 1 s; scaling each grain by the
    // square root of that keeps the cloud at a steady level as either changes.
    const auto overlap = juce::jmax (1.0f, density * grainLengthSamples / sampleRateF);
    const auto grainGain = 1.0f / std::sqrt (overlap);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        grainClock += 1.0f;

        if (grainClock >= interval)
        {
            grainClock -= interval;
            triggerGrain (positionSamples, spraySamples, spreadSamples,
                          grainLengthSamples, ratio, grainGain);
        }

        std::array<float, 2> wet { 0.0f, 0.0f };

        for (auto& grain : grains)
        {
            if (! grain.active)
                continue;

            const auto progress = juce::jlimit (0.0f, 1.0f, grain.age / grain.length);
            const auto windowIndex = (int) (progress * (float) (windowTable.size() - 1));
            const auto window = windowTable[(size_t) windowIndex];

            // Reading first keeps the grain from seeing the sample written
            // this frame, which would otherwise shorten every delay by one.
            for (int channel = 0; channel < numChannels; ++channel)
            {
                // The delay only has to move when the grain plays at a
                // different speed: a constant delay is unity playback.
                const auto delay = grain.startDelay[(size_t) channel]
                                       - grain.age * (grain.ratio - 1.0f);
                wet[(size_t) channel] += delayLine.read (channel, delay) * window * grain.gain;
            }

            grain.age += 1.0f;

            if (grain.age >= grain.length)
                grain.active = false;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            delayLine.write (channel, input + wet[(size_t) channel] * feedbackGain);
        }

        delayLine.advance();

        const auto wetAmount = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            buffer.setSample (channel, sample,
                              input * (1.0f - wetAmount) + wet[(size_t) channel] * wetAmount);
        }
    }
}

void MyFirstGranularDelayAudioProcessor::triggerGrain (float positionSamples, float spraySamples,
                                                      float spreadSamples, float grainLengthSamples,
                                                      float ratio, float gain)
{
    const auto capacity = (float) delayLine.getCapacity();

    // A free voice if there is one, otherwise the oldest grain. Stealing the
    // oldest keeps the pool allocation-free without dropping the new grain.
    Grain* voice = nullptr;
    auto oldestProgress = -1.0f;

    for (auto& grain : grains)
    {
        if (! grain.active)
        {
            voice = &grain;
            break;
        }

        const auto progress = grain.age / grain.length;

        if (progress > oldestProgress)
        {
            oldestProgress = progress;
            voice = &grain;
        }
    }

    if (voice == nullptr)
        return;

    // A grain must not read past the write head, so the start delay covers the
    // whole window even at the fastest playback rate.
    const auto minimumStart = juce::jmin (capacity - 4.0f,
                                          grainLengthSamples * (ratio - 1.0f) + 2.0f);

    const auto jitterLeft  = spraySamples * noise[0].next() * 0.5f;
    const auto jitterRight = spraySamples * noise[1].next() * 0.5f;

    voice->active = true;
    voice->age = 0.0f;
    voice->length = grainLengthSamples;
    voice->ratio = ratio;
    voice->gain = gain;
    voice->startDelay[0] = juce::jlimit (minimumStart, capacity - 2.0f,
                                         positionSamples + jitterLeft);
    voice->startDelay[1] = juce::jlimit (minimumStart, capacity - 2.0f,
                                         positionSamples + spreadSamples + jitterRight);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGranularDelayAudioProcessor::createEditor()
{
    return new MyFirstGranularDelayAudioProcessorEditor (*this);
}

bool MyFirstGranularDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGranularDelayAudioProcessor::getName() const
{
    return "MyFirstGranularDelay";
}

bool MyFirstGranularDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGranularDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstGranularDelayAudioProcessor::isMidiEffect() const { return false; }

double MyFirstGranularDelayAudioProcessor::getTailLengthSeconds() const
{
    // The longest position plus one grain, and a couple of feedback repeats.
    return 3.0;
}

//==============================================================================
int MyFirstGranularDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGranularDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGranularDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGranularDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGranularDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGranularDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGranularDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGranularDelayAudioProcessor();
}
