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

    juce::String formatHertz (float hertz, int)
    {
        const auto rounded = std::round (hertz);

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // The longest time the TIME parameter can reach; the delay lines are sized
    // from this so a parameter change never reallocates on the audio thread.
    constexpr float maximumDelaySeconds = 2.0f;
    constexpr float minimumDelaySamples = 1.0f;

    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstStereoDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        makeLogRange (10.0f, 2000.0f, 375.0f), 375.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 95.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCut, versionHint }, "Low Cut",
        makeLogRange (20.0f, 2000.0f, 120.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCut, versionHint }, "High Cut",
        makeLogRange (500.0f, 18000.0f, 8000.0f), 8000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::pingPong, versionHint }, "Ping-Pong", true));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstStereoDelayAudioProcessor::MyFirstStereoDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeParameter     = apvts.getRawParameterValue (ParamIDs::time);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    lowCutParameter   = apvts.getRawParameterValue (ParamIDs::lowCut);
    highCutParameter  = apvts.getRawParameterValue (ParamIDs::highCut);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    pingPongParameter = apvts.getRawParameterValue (ParamIDs::pingPong);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstStereoDelayAudioProcessor::~MyFirstStereoDelayAudioProcessor() = default;

//==============================================================================
void MyFirstStereoDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (sampleRate * (double) (maximumDelaySeconds + 0.05f)) + 4;

    for (auto& line : delayLines)
        line.prepare (2, capacity);

    for (auto& filter : highPassFilters)
        filter.reset();

    for (auto& filter : lowPassFilters)
        filter.reset();

    smoothedDelaySamples.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    // Snap the delay to whole samples. The TIME parameter round-trips through
    // a normalised value, so the exact time can land a fraction of a sample
    // off; linear interpolation would then split the first echo.
    const auto timeSamples = std::round (juce::jlimit (minimumDelaySamples, (float) capacity - 2.0f,
                                                       timeParameter->load() * 0.001f * (float) sampleRate));
    smoothedDelaySamples.setCurrentAndTargetValue (timeSamples);

    // A session saved with the bypass engaged starts silent instead of ramping
    // down from the stored mix on the first block.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstStereoDelayAudioProcessor::releaseResources()
{
}

bool MyFirstStereoDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstStereoDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstStereoDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstStereoDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto capacity = delayLines[0].getCapacity();

    smoothedDelaySamples.setTargetValue (
        std::round (juce::jlimit (minimumDelaySamples, (float) capacity - 2.0f,
                                  timeParameter->load() * 0.001f * (float) sampleRate)));

    const auto feedbackGain = juce::jlimit (0.0f, 0.95f, feedbackParameter->load() * 0.01f);
    const auto pingPong = numChannels == 2 && pingPongParameter->load() > 0.5f;

    // Retuning the feedback filters is cheap and per block, never per sample.
    const auto highPassCoefficients = waives::dsp::highPass (sampleRate, lowCutParameter->load(), 0.707);
    const auto lowPassCoefficients  = waives::dsp::lowPass  (sampleRate, highCutParameter->load(), 0.707);

    for (size_t channel = 0; channel < highPassFilters.size(); ++channel)
    {
        highPassFilters[channel].setCoefficients (highPassCoefficients);
        lowPassFilters[channel].setCoefficients (lowPassCoefficients);
    }

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto delaySamples = smoothedDelaySamples.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        std::array<float, 2> delayed { 0.0f, 0.0f };
        std::array<float, 2> feedbackSignal { 0.0f, 0.0f };

        // Read first: the line must not see the sample written this frame.
        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto tap = delayLines[index].read (channel, delaySamples);
            delayed[index] = tap;
            feedbackSignal[index] = lowPassFilters[index].processSample (
                highPassFilters[index].processSample (tap)) * feedbackGain;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            // Cross-feeding the repeats is what makes the echoes alternate
            // between the speakers; without it each side repeats on its own.
            const auto feedbackSource = pingPong ? (size_t) (1 - channel) : index;
            const auto input = buffer.getSample (channel, sample);

            delayLines[index].write (channel, input + feedbackSignal[feedbackSource]);
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto input = buffer.getSample (channel, sample);

            delayLines[index].advance();
            buffer.setSample (channel, sample, input * (1.0f - wet) + delayed[index] * wet);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstStereoDelayAudioProcessor::createEditor()
{
    return new MyFirstStereoDelayAudioProcessorEditor (*this);
}

bool MyFirstStereoDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstStereoDelayAudioProcessor::getName() const
{
    return "MyFirstStereoDelay";
}

bool MyFirstStereoDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstStereoDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstStereoDelayAudioProcessor::isMidiEffect() const { return false; }

double MyFirstStereoDelayAudioProcessor::getTailLengthSeconds() const
{
    // Two full delay periods of feedback, which covers every practical setting
    // without holding the host's offline render open forever.
    return 2.0 * (double) maximumDelaySeconds;
}

//==============================================================================
int MyFirstStereoDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstStereoDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstStereoDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstStereoDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstStereoDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstStereoDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstStereoDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstStereoDelayAudioProcessor();
}
