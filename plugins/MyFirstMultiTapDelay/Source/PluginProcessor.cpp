#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <array>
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
        return juce::String (milliseconds, milliseconds < 100.0f ? 1 : 0) + " ms";
    }

    juce::String formatHertz (float hertz, int)
    {
        return juce::String (hertz, hertz < 100.0f ? 1 : 0) + " Hz";
    }

    juce::String formatDecibels (float decibels, int)
    {
        return juce::String (decibels, 1) + " dB";
    }

    juce::String formatPercent (float percent, int)
    {
        return juce::String (percent, 0) + " %";
    }

    constexpr int maxTaps = 8;

    // Coefficient refresh interval: retuning four biquads every sample is
    // wasted work, and 32 samples is well below the audible step size.
    constexpr int filterUpdateInterval = 32;

    // The line has to hold the last of eight taps at the slowest spacing, plus
    // room for the interpolation read.
    constexpr double maxSpacingSeconds = 0.5;
    constexpr double delayLineSeconds = maxSpacingSeconds * (double) maxTaps + 0.5;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultiTapDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Tap Spacing",
        makeLogRange (20.0f, 500.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatMilliseconds (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamIDs::taps, versionHint }, "Taps", 2, maxTaps, 4));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Tap Decay",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.1f }, 6.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatDecibels (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCut, versionHint }, "Low Cut",
        makeLogRange (20.0f, 1000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatHertz (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCut, versionHint }, "High Cut",
        makeLogRange (1000.0f, 18000.0f, 6000.0f), 9000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatHertz (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultiTapDelayAudioProcessor::MyFirstMultiTapDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeParameter     = apvts.getRawParameterValue (ParamIDs::time);
    tapsParameter     = apvts.getRawParameterValue (ParamIDs::taps);
    decayParameter    = apvts.getRawParameterValue (ParamIDs::decay);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    lowCutParameter   = apvts.getRawParameterValue (ParamIDs::lowCut);
    highCutParameter  = apvts.getRawParameterValue (ParamIDs::highCut);
    widthParameter    = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultiTapDelayAudioProcessor::~MyFirstMultiTapDelayAudioProcessor() = default;

//==============================================================================
void MyFirstMultiTapDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto numChannels = juce::jmax (1, getTotalNumOutputChannels());
    delayLine.prepare (numChannels, (int) std::ceil (sampleRate * delayLineSeconds) + 4);
    delayLine.reset();

    lowCutLeft.reset();
    lowCutRight.reset();
    highCutLeft.reset();
    highCutRight.reset();

    constexpr double rampSeconds = 0.02;
    smoothedTapSpacing.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    // Start on the current settings: a session saved with the bypass engaged
    // must not leak a block of the effect before the ramp finishes.
    smoothedTapSpacing.setCurrentAndTargetValue (
        juce::jlimit (20.0f, 500.0f, timeParameter->load()) * 0.001f * (float) sampleRate);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    updateFilterCoefficients (sampleRate);
}

void MyFirstMultiTapDelayAudioProcessor::releaseResources()
{
}

bool MyFirstMultiTapDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessor::updateFilterCoefficients (double sampleRate)
{
    const auto lowCutHertz  = juce::jlimit (20.0f, 1000.0f, lowCutParameter->load());
    const auto highCutHertz = juce::jlimit (1000.0f, 18000.0f, highCutParameter->load());

    const auto highPassCoefficients = waives::dsp::highPass (sampleRate, (double) lowCutHertz, 0.707);
    const auto lowPassCoefficients  = waives::dsp::lowPass (sampleRate, (double) highCutHertz, 0.707);

    lowCutLeft.setCoefficients (highPassCoefficients);
    lowCutRight.setCoefficients (highPassCoefficients);
    highCutLeft.setCoefficients (lowPassCoefficients);
    highCutRight.setCoefficients (lowPassCoefficients);
}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultiTapDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultiTapDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto numTaps = juce::jlimit (2, maxTaps, (int) std::lround (tapsParameter->load()));
    activeTaps.store (numTaps, std::memory_order_relaxed);

    const auto decayDecibels = juce::jlimit (0.0f, 12.0f, decayParameter->load());
    const auto decayGain = std::pow (10.0f, -decayDecibels / 20.0f);

    // Each successive tap is `decay` dB quieter than the one before it.
    std::array<float, maxTaps> tapLevels {};

    for (int tap = 0; tap < numTaps; ++tap)
        tapLevels[(size_t) tap] = std::pow (decayGain, (float) tap);

    const auto feedback = juce::jlimit (0.0f, 0.9f, feedbackParameter->load() * 0.01f);
    const auto width    = juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f);
    const auto tapCount = (float) numTaps;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f
                                         : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto spacingSamples = juce::jlimit (20.0f, 500.0f, timeParameter->load())
                                 * 0.001f * (float) sampleRate;
    smoothedTapSpacing.setTargetValue (spacingSamples);
    tapSpacingSamples.store (spacingSamples, std::memory_order_relaxed);

    const auto capacityLimit = (float) delayLine.getCapacity() - 2.0f;

    for (int start = 0; start < numSamples; start += filterUpdateInterval)
    {
        updateFilterCoefficients (sampleRate);

        const auto chunkEnd = juce::jmin (numSamples, start + filterUpdateInterval);

        for (int sample = start; sample < chunkEnd; ++sample)
        {
            const auto tapSpacing = smoothedTapSpacing.getNextValue();
            const auto wetAmount  = smoothedWet.getNextValue();

            const auto dryLeft  = buffer.getSample (0, sample);
            const auto dryRight = numChannels > 1 ? buffer.getSample (1, sample) : dryLeft;

            float wetLeft  = 0.0f;
            float wetRight = 0.0f;

            for (int tap = 0; tap < numTaps; ++tap)
            {
                const auto delaySamples = tapSpacing * (float) (tap + 1);

                if (delaySamples > capacityLimit)
                    break;

                const auto tapLeft  = delayLine.read (0, delaySamples);
                const auto tapRight = numChannels > 1 ? delayLine.read (1, delaySamples) : tapLeft;

                // Alternating taps lean left and right; width 0 keeps both at
                // unity, so a centred pattern is a plain mono sum of the taps.
                // A mono signal has nowhere to pan, so it stays at unity.
                const auto pan = numChannels > 1
                                     ? width * ((tap % 2 == 0) ? -1.0f : 1.0f)
                                     : 0.0f;
                const auto gainLeft  = std::sqrt (1.0f - juce::jmax (0.0f, pan));
                const auto gainRight = std::sqrt (1.0f + juce::jmin (0.0f, pan));

                const auto level = tapLevels[(size_t) tap];

                wetLeft  += tapLeft  * level * gainLeft;
                wetRight += tapRight * level * gainRight;
            }

            // Dividing by the tap count bounds the loop gain at `feedback`,
            // so eight unity taps cannot make the feedback path grow.
            const auto feedbackLeft  = highCutLeft.processSample (lowCutLeft.processSample (wetLeft / tapCount));
            const auto feedbackRight = highCutRight.processSample (lowCutRight.processSample (wetRight / tapCount));

            delayLine.write (0, dryLeft + feedback * feedbackLeft);

            if (numChannels > 1)
                delayLine.write (1, dryRight + feedback * feedbackRight);

            delayLine.advance();

            buffer.setSample (0, sample, dryLeft * (1.0f - wetAmount) + wetLeft * wetAmount);

            if (numChannels > 1)
                buffer.setSample (1, sample, dryRight * (1.0f - wetAmount) + wetRight * wetAmount);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultiTapDelayAudioProcessor::createEditor()
{
    return new MyFirstMultiTapDelayAudioProcessorEditor (*this);
}

bool MyFirstMultiTapDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultiTapDelayAudioProcessor::getName() const
{
    return "MyFirstMultiTapDelay";
}

bool MyFirstMultiTapDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultiTapDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultiTapDelayAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMultiTapDelayAudioProcessor::getTailLengthSeconds() const
{
    // The last tap plus a few feedback repeats at the slowest spacing.
    return delayLineSeconds;
}

//==============================================================================
int MyFirstMultiTapDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultiTapDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultiTapDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultiTapDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultiTapDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultiTapDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultiTapDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultiTapDelayAudioProcessor();
}
