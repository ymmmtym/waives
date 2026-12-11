#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        if (milliseconds >= 999.5f)
            return juce::String (milliseconds / 1000.0f, 2) + " s";

        return juce::String (milliseconds, 0) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" must be tested first: every "20 ms" also ends in "s".
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        if (trimmed.containsIgnoreCase ("s"))
            return numeric * 1000.0f;

        return numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr float minimumTimeMs = 10.0f;
    constexpr float maximumTimeMs = 2000.0f;

    // The reverse tap reaches twice the period behind the write head, so the
    // line has to hold two full periods.
    constexpr double maximumDelaySeconds = 2.0 * (double) maximumTimeMs * 0.001;

    constexpr float maximumFeedback = 0.9f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstReverseDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        makeLogRange (minimumTimeMs, maximumTimeMs, 300.0f), 400.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstReverseDelayAudioProcessor::MyFirstReverseDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeParameter     = apvts.getRawParameterValue (ParamIDs::time);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    dampingParameter  = apvts.getRawParameterValue (ParamIDs::damping);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstReverseDelayAudioProcessor::~MyFirstReverseDelayAudioProcessor() = default;

//==============================================================================
void MyFirstReverseDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (maximumDelaySeconds * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedFeedback.reset (sampleRate, rampSeconds);
    smoothedPeriod.reset (sampleRate, rampSeconds);
    smoothedDamping.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedFeedback.setCurrentAndTargetValue (juce::jmin (maximumFeedback,
                                                           feedbackParameter->load() * 0.01f));
    smoothedPeriod.setCurrentAndTargetValue (
        juce::jmax (1.0f, (float) (timeParameter->load() * 0.001 * juce::jmax (1.0, sampleRate))));
    smoothedDamping.setCurrentAndTargetValue (dampingParameter->load() * 0.01f);

    phase = 0.0;
    dampingState.fill (0.0f);
}

void MyFirstReverseDelayAudioProcessor::releaseResources()
{
}

//==============================================================================
bool MyFirstReverseDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstReverseDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstReverseDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstReverseDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedFeedback.setTargetValue (juce::jmin (maximumFeedback,
                                                 feedbackParameter->load() * 0.01f));
    smoothedPeriod.setTargetValue (
        juce::jmax (1.0f, (float) (timeParameter->load() * 0.001 * sampleRate)));
    smoothedDamping.setTargetValue (dampingParameter->load() * 0.01f);

    // 0 % damping keeps the full band, 100 % closes the repeat down to a
    // dull thud; the exponential mapping spreads the useful range evenly.
    const auto dampingCoefficient = [sampleRate] (float damping)
    {
        const auto cutoff = 18000.0 * std::pow (300.0 / 18000.0, (double) damping);
        return (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * cutoff / sampleRate));
    };

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wetMix = smoothedWet.getNextValue();
        const auto feedback = smoothedFeedback.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto period = smoothedPeriod.getNextValue();
        const auto damping = dampingCoefficient (smoothedDamping.getNextValue());

        // One period per pass. The tap walks from one sample behind the write
        // head to two periods behind it, so the previous period is replayed
        // backwards at normal speed.
        const auto delaySamples = 2.0f * (float) phase * period + 1.0f;

        // Zero at both ends of the period: the tap jumps back to the newest
        // sample there, and the fade hides that jump.
        const auto envelope = std::sin (juce::MathConstants<float>::pi * (float) phase);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto played = delayLine.read (channel, delaySamples) * envelope;

            if (channel < (int) dampingState.size())
                dampingState[(size_t) channel] += damping * (played - dampingState[(size_t) channel]);

            const auto damped = channel < (int) dampingState.size() ? dampingState[(size_t) channel]
                                                                   : played;

            delayLine.write (channel, std::clamp (dry + feedback * damped, -4.0f, 4.0f));

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wetMix) + played * wetMix * outputGain);
        }

        delayLine.advance();

        phase += 1.0 / (double) juce::jmax (1.0f, period);

        if (phase >= 1.0)
            phase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstReverseDelayAudioProcessor::createEditor()
{
    return new MyFirstReverseDelayAudioProcessorEditor (*this);
}

bool MyFirstReverseDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstReverseDelayAudioProcessor::getName() const
{
    return "MyFirstReverseDelay";
}

bool MyFirstReverseDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstReverseDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstReverseDelayAudioProcessor::isMidiEffect() const { return false; }

// The feedback path keeps ringing long after the input stops.
double MyFirstReverseDelayAudioProcessor::getTailLengthSeconds() const { return 4.0; }

//==============================================================================
int MyFirstReverseDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstReverseDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstReverseDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstReverseDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstReverseDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstReverseDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstReverseDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstReverseDelayAudioProcessor();
}
