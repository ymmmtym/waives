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
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    // "ms" must be tested before "s": every "20 ms" also ends in "s".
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

    // The longest time a band can reach; every delay line is sized from this so
    // a parameter change never reallocates on the audio thread.
    constexpr float maximumDelaySeconds = 2.0f;
    constexpr float minimumDelaySamples = 1.0f;
    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto addTime = [&layout] (const char* id, const char* name, float defaultValue)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            makeLogRange (10.0f, 2000.0f, 250.0f), defaultValue,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatMilliseconds)
                .withValueFromStringFunction (parseMilliseconds)));
    };

    const auto addFeedback = [&layout] (const char* id, const char* name, float defaultValue)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, defaultValue,
            juce::AudioParameterFloatAttributes().withLabel ("%")
                .withStringFromValueFunction (formatPercent)));
    };

    const auto addLevel = [&layout] (const char* id, const char* name)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, versionHint }, name,
            juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
            juce::AudioParameterFloatAttributes().withLabel ("%")
                .withStringFromValueFunction (formatPercent)));
    };

    addTime (ParamIDs::lowTime,  "Low Time",  375.0f);
    addTime (ParamIDs::midTime,  "Mid Time",  250.0f);
    addTime (ParamIDs::highTime, "High Time", 125.0f);

    addFeedback (ParamIDs::lowFeedback,  "Low Feedback",  25.0f);
    addFeedback (ParamIDs::midFeedback,  "Mid Feedback",  35.0f);
    addFeedback (ParamIDs::highFeedback, "High Feedback", 20.0f);

    addLevel (ParamIDs::lowLevel,  "Low Level");
    addLevel (ParamIDs::midLevel,  "Mid Level");
    addLevel (ParamIDs::highLevel, "High Level");

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCrossover, versionHint }, "Low Crossover",
        makeLogRange (60.0f, 600.0f, 200.0f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCrossover, versionHint }, "High Crossover",
        makeLogRange (1200.0f, 8000.0f, 2000.0f), 2000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandDelayAudioProcessor::MyFirstMultibandDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowTimeParameter       = apvts.getRawParameterValue (ParamIDs::lowTime);
    midTimeParameter       = apvts.getRawParameterValue (ParamIDs::midTime);
    highTimeParameter      = apvts.getRawParameterValue (ParamIDs::highTime);
    lowFeedbackParameter   = apvts.getRawParameterValue (ParamIDs::lowFeedback);
    midFeedbackParameter   = apvts.getRawParameterValue (ParamIDs::midFeedback);
    highFeedbackParameter  = apvts.getRawParameterValue (ParamIDs::highFeedback);
    lowLevelParameter      = apvts.getRawParameterValue (ParamIDs::lowLevel);
    midLevelParameter      = apvts.getRawParameterValue (ParamIDs::midLevel);
    highLevelParameter     = apvts.getRawParameterValue (ParamIDs::highLevel);
    lowCrossoverParameter  = apvts.getRawParameterValue (ParamIDs::lowCrossover);
    highCrossoverParameter = apvts.getRawParameterValue (ParamIDs::highCrossover);
    mixParameter           = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter        = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandDelayAudioProcessor::~MyFirstMultibandDelayAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (sampleRate * (double) (maximumDelaySeconds + 0.05f)) + 4;

    for (auto& line : delayLines)
        line.prepare (2, capacity);

    for (auto* filters : { &lowSplitFilters, &midHighPassFilters,
                           &midLowPassFilters, &highSplitFilters })
        for (auto& filter : *filters)
            filter.reset();

    for (auto& smoother : smoothedDelaySamples)
        smoother.reset (sampleRate, rampSeconds);

    for (auto& smoother : smoothedLevels)
        smoother.reset (sampleRate, rampSeconds);

    smoothedWet.reset (sampleRate, rampSeconds);

    const std::array<const std::atomic<float>*, 3> timeParameters {
        lowTimeParameter, midTimeParameter, highTimeParameter
    };
    const std::array<const std::atomic<float>*, 3> levelParameters {
        lowLevelParameter, midLevelParameter, highLevelParameter
    };

    for (size_t band = 0; band < 3; ++band)
    {
        const auto samples = std::round (juce::jlimit (minimumDelaySamples, (float) capacity - 2.0f,
                                                       timeParameters[band]->load() * 0.001f
                                                           * (float) sampleRate));
        smoothedDelaySamples[band].setCurrentAndTargetValue (samples);
        smoothedLevels[band].setCurrentAndTargetValue (levelParameters[band]->load() * 0.01f);
    }

    // A session saved with the bypass engaged starts silent instead of ramping
    // down from the stored mix on the first block.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstMultibandDelayAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    const auto lowCrossover = lowCrossoverParameter->load();
    const auto highCrossover = highCrossoverParameter->load();

    const auto lowCoefficients       = waives::dsp::lowPass  (sampleRate, lowCrossover, 0.70710678);
    const auto midHighCoefficients   = waives::dsp::highPass (sampleRate, lowCrossover, 0.70710678);
    const auto midLowCoefficients    = waives::dsp::lowPass  (sampleRate, highCrossover, 0.70710678);
    const auto highCoefficients      = waives::dsp::highPass (sampleRate, highCrossover, 0.70710678);

    for (size_t channel = 0; channel < lowSplitFilters.size(); ++channel)
    {
        lowSplitFilters[channel].setCoefficients (lowCoefficients);
        midHighPassFilters[channel].setCoefficients (midHighCoefficients);
        midLowPassFilters[channel].setCoefficients (midLowCoefficients);
        highSplitFilters[channel].setCoefficients (highCoefficients);
    }

    const std::array<const std::atomic<float>*, 3> timeParameters {
        lowTimeParameter, midTimeParameter, highTimeParameter
    };
    const std::array<const std::atomic<float>*, 3> feedbackParameters {
        lowFeedbackParameter, midFeedbackParameter, highFeedbackParameter
    };
    const std::array<const std::atomic<float>*, 3> levelParameters {
        lowLevelParameter, midLevelParameter, highLevelParameter
    };

    std::array<float, 3> feedbackGains {};

    for (size_t band = 0; band < 3; ++band)
    {
        smoothedDelaySamples[band].setTargetValue (
            std::round (juce::jlimit (minimumDelaySamples, (float) capacity - 2.0f,
                                      timeParameters[band]->load() * 0.001f * (float) sampleRate)));
        smoothedLevels[band].setTargetValue (levelParameters[band]->load() * 0.01f);
        feedbackGains[band] = juce::jlimit (0.0f, 0.9f, feedbackParameters[band]->load() * 0.01f);
    }

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        std::array<float, 3> bandDelaySamples {};
        std::array<float, 3> bandLevels {};

        for (size_t band = 0; band < 3; ++band)
        {
            bandDelaySamples[band] = smoothedDelaySamples[band].getNextValue();
            bandLevels[band] = smoothedLevels[band].getNextValue();
        }

        std::array<std::array<float, 2>, 3> bandInputs {};
        std::array<std::array<float, 2>, 3> delayed {};

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry = buffer.getSample (channel, sample);

            bandInputs[0][index] = lowSplitFilters[index].processSample (dry);
            bandInputs[1][index] = midLowPassFilters[index].processSample (
                midHighPassFilters[index].processSample (dry));
            bandInputs[2][index] = highSplitFilters[index].processSample (dry);
        }

        // Read every band before writing, so a zero-time line cannot return the
        // sample written this frame.
        for (size_t band = 0; band < 3; ++band)
            for (int channel = 0; channel < numChannels; ++channel)
                delayed[band][(size_t) channel] = delayLines[band].read (
                    channel, bandDelaySamples[band]);

        for (size_t band = 0; band < 3; ++band)
            for (int channel = 0; channel < numChannels; ++channel)
                delayLines[band].write (
                    channel,
                    bandInputs[band][(size_t) channel]
                        + delayed[band][(size_t) channel] * feedbackGains[band]);

        for (auto& line : delayLines)
            line.advance();

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry = buffer.getSample (channel, sample);

            const auto wetSample = delayed[0][index] * bandLevels[0]
                                 + delayed[1][index] * bandLevels[1]
                                 + delayed[2][index] * bandLevels[2];

            buffer.setSample (channel, sample, dry * (1.0f - wet) + wetSample * wet);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandDelayAudioProcessor::createEditor()
{
    return new MyFirstMultibandDelayAudioProcessorEditor (*this);
}

bool MyFirstMultibandDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandDelayAudioProcessor::getName() const
{
    return "MyFirstMultibandDelay";
}

bool MyFirstMultibandDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandDelayAudioProcessor::isMidiEffect() const { return false; }

double MyFirstMultibandDelayAudioProcessor::getTailLengthSeconds() const
{
    // Two full delay periods of feedback, which covers every practical setting
    // without holding the host's offline render open forever.
    return 2.0 * (double) maximumDelaySeconds;
}

//==============================================================================
int MyFirstMultibandDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandDelayAudioProcessor();
}
