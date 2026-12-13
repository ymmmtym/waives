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

    juce::String formatPercent (float percent, int)
    {
        return juce::String (percent, 1) + " %";
    }

    juce::String formatPan (float pan, int)
    {
        if (std::abs (pan) < 0.05f)
            return "C";

        return (pan < 0.0f ? "L " : "R ") + juce::String (std::round (std::abs (pan)), 0);
    }

    float parsePan (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.retainCharacters ("0123456789.-").getFloatValue();

        if (trimmed.startsWithIgnoreCase ("l"))
            return -std::abs (numeric);

        if (trimmed.startsWithIgnoreCase ("r"))
            return std::abs (numeric);

        return numeric;
    }

    // The longest time a tap can reach; the delay lines are sized from this so
    // a parameter change never reallocates on the audio thread.
    constexpr float maximumDelaySeconds = 2.0f;
    constexpr float minimumDelaySamples = 1.0f;

    constexpr double rampSeconds = 0.02;

    struct TapDefaults
    {
        const char* timeID;
        const char* levelID;
        const char* panID;
        float time;
        float level;
        float pan;
    };

    constexpr TapDefaults tapDefaults[MyFirstMultiTapDelayAudioProcessor::numTaps] = {
        { ParamIDs::tap1Time, ParamIDs::tap1Level, ParamIDs::tap1Pan, 250.0f, 100.0f, -60.0f },
        { ParamIDs::tap2Time, ParamIDs::tap2Level, ParamIDs::tap2Pan, 500.0f,  60.0f,  60.0f },
        { ParamIDs::tap3Time, ParamIDs::tap3Level, ParamIDs::tap3Pan, 750.0f,  40.0f, -30.0f },
        { ParamIDs::tap4Time, ParamIDs::tap4Level, ParamIDs::tap4Pan, 1000.0f, 25.0f,  30.0f },
    };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultiTapDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    for (size_t tap = 0; tap < numTaps; ++tap)
    {
        const auto& defaults = tapDefaults[tap];
        const auto number = juce::String ((int) tap + 1);

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { defaults.timeID, versionHint }, "Tap " + number + " Time",
            makeLogRange (10.0f, 2000.0f, 375.0f), defaults.time,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatMilliseconds)
                .withValueFromStringFunction (parseMilliseconds)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { defaults.levelID, versionHint }, "Tap " + number + " Level",
            juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, defaults.level,
            juce::AudioParameterFloatAttributes().withLabel ("%")
                .withStringFromValueFunction (formatPercent)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { defaults.panID, versionHint }, "Tap " + number + " Pan",
            juce::NormalisableRange<float> { -100.0f, 100.0f, 1.0f }, defaults.pan,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction (formatPan)
                .withValueFromStringFunction (parsePan)));
    }

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 30.0f,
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
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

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
    for (size_t tap = 0; tap < numTaps; ++tap)
    {
        timeParameters[tap]  = apvts.getRawParameterValue (tapDefaults[tap].timeID);
        levelParameters[tap] = apvts.getRawParameterValue (tapDefaults[tap].levelID);
        panParameters[tap]   = apvts.getRawParameterValue (tapDefaults[tap].panID);
    }

    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    lowCutParameter   = apvts.getRawParameterValue (ParamIDs::lowCut);
    highCutParameter  = apvts.getRawParameterValue (ParamIDs::highCut);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultiTapDelayAudioProcessor::~MyFirstMultiTapDelayAudioProcessor() = default;

//==============================================================================
float MyFirstMultiTapDelayAudioProcessor::tapDelaySamples (size_t tap, double sampleRate,
                                                           int capacity) const
{
    const auto milliseconds = timeParameters[tap]->load();
    const auto samples = milliseconds * 0.001f * (float) sampleRate;

    // Snapping to whole samples keeps the first echo exact: the TIME parameter
    // round-trips through a normalised value, so it can land a fraction of a
    // sample off and linear interpolation would split the impulse.
    return std::round (juce::jlimit (minimumDelaySamples, (float) capacity - 2.0f, samples));
}

void MyFirstMultiTapDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (sampleRate * (double) (maximumDelaySeconds + 0.05f)) + 4;

    for (auto& line : delayLines)
        line.prepare (1, capacity);

    for (auto& filter : highPassFilters)
        filter.reset();

    for (auto& filter : lowPassFilters)
        filter.reset();

    for (size_t tap = 0; tap < numTaps; ++tap)
    {
        smoothedTapSamples[tap].reset (sampleRate, rampSeconds);
        smoothedTapSamples[tap].setCurrentAndTargetValue (
            tapDelaySamples (tap, sampleRate, capacity));
    }

    smoothedWet.reset (sampleRate, rampSeconds);

    // A session saved with bypass engaged starts silent instead of ramping down
    // from the stored mix on the first block.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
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
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), 2);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto capacity = delayLines[0].getCapacity();

    std::array<float, numTaps> levels   {};
    std::array<float, numTaps> panLeft  {};
    std::array<float, numTaps> panRight {};
    auto levelSum = 0.0f;

    for (size_t tap = 0; tap < numTaps; ++tap)
    {
        smoothedTapSamples[tap].setTargetValue (tapDelaySamples (tap, sampleRate, capacity));

        levels[tap] = juce::jlimit (0.0f, 1.0f, levelParameters[tap]->load() * 0.01f);
        levelSum += levels[tap];

        const auto pan = juce::jlimit (-1.0f, 1.0f, panParameters[tap]->load() * 0.01f);

        // Balance law: a centred tap keeps unity in both channels, and panning
        // attenuates the opposite side rather than boosting the near side.
        panLeft[tap]  = pan < 0.0f ? 1.0f : 1.0f - pan;
        panRight[tap] = pan > 0.0f ? 1.0f : 1.0f + pan;
    }

    // Four unity taps would make the feedback loop four times hotter, so divide
    // by the summed tap level. The loop gain then never exceeds FEEDBACK.
    const auto feedbackGain = juce::jlimit (0.0f, 0.9f, feedbackParameter->load() * 0.01f)
                              / juce::jmax (1.0f, levelSum);

    const auto highPassCoefficients = waives::dsp::highPass (sampleRate,
                                                             lowCutParameter->load(), 0.707);
    const auto lowPassCoefficients  = waives::dsp::lowPass  (sampleRate,
                                                             highCutParameter->load(), 0.707);

    for (size_t channel = 0; channel < highPassFilters.size(); ++channel)
    {
        highPassFilters[channel].setCoefficients (highPassCoefficients);
        lowPassFilters[channel].setCoefficients (lowPassCoefficients);
    }

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wetMix = smoothedWet.getNextValue();
        std::array<float, 2> wet { 0.0f, 0.0f };

        for (size_t tap = 0; tap < numTaps; ++tap)
        {
            const auto delay = smoothedTapSamples[tap].getNextValue();
            const auto level = levels[tap];

            if (numChannels == 1)
            {
                wet[0] += delayLines[0].read (0, delay) * level;
            }
            else
            {
                wet[0] += delayLines[0].read (0, delay) * level * panLeft[tap];
                wet[1] += delayLines[1].read (0, delay) * level * panRight[tap];
            }
        }

        // Read first, then write: the line must not see the sample written this
        // frame. The summed taps are what repeats, so the pattern survives.
        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto filtered = lowPassFilters[index].processSample (
                highPassFilters[index].processSample (wet[index]));

            delayLines[index].write (0, buffer.getSample (channel, sample)
                                            + filtered * feedbackGain);
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry = buffer.getSample (channel, sample);

            delayLines[index].advance();
            buffer.setSample (channel, sample, dry * (1.0f - wetMix) + wet[index] * wetMix);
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
    // Two full delay periods of feedback, which covers every practical setting
    // without holding the host's offline render open forever.
    return 2.0 * (double) maximumDelaySeconds;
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
