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

    juce::String formatHertz (float hertz, int)
    {
        // Choose the unit after rounding so 0.9999 Hz never prints as
        // "1000 mHz", which parses back as 1 Hz.
        if (hertz >= 0.9995f)
            return juce::String (hertz, 2) + " Hz";

        return juce::String (hertz * 1000.0f, 0) + " mHz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("mhz") ? numeric * 0.001f : numeric;
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        // "ms" must be tested before "s": every "20 ms" also ends in "s".
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr double maximumDelayMs = 2000.0;
    // Modulation moves the read position around the base delay, so the line
    // needs headroom on top of the longest time the user can dial in.
    constexpr double delayHeadroomMs = 60.0;

    constexpr double wowRateHz = 0.6;
    constexpr double flutterRateHz = 7.0;
    // One percent of the delay time at the top of the Wow knob. At 375 ms that
    // is a 3.75 ms swing, roughly the wobble of a worn tape.
    constexpr double maximumWowFraction = 0.010;
    constexpr double flutterShareOfWow = 0.25;

    constexpr int controlBlockSize = 32;
    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstTapeEchoAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::time, versionHint }, "Time",
        makeLogRange (10.0f, 2000.0f, 400.0f), 375.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 95.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::wow, versionHint }, "Wow & Flutter",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        makeLogRange (500.0f, 16000.0f, 3000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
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

MyFirstTapeEchoAudioProcessor::MyFirstTapeEchoAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    timeParameter     = apvts.getRawParameterValue (ParamIDs::time);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    wowParameter      = apvts.getRawParameterValue (ParamIDs::wow);
    toneParameter     = apvts.getRawParameterValue (ParamIDs::tone);
    driveParameter    = apvts.getRawParameterValue (ParamIDs::drive);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstTapeEchoAudioProcessor::~MyFirstTapeEchoAudioProcessor() = default;

//==============================================================================
void MyFirstTapeEchoAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil ((maximumDelayMs + delayHeadroomMs) * 0.001
                                           * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    smoothedTime.reset (sampleRate, rampSeconds);
    smoothedFeedback.reset (sampleRate, rampSeconds);
    smoothedWow.reset (sampleRate, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);
    smoothedDrive.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    smoothedTime.setCurrentAndTargetValue (timeParameter->load());
    smoothedFeedback.setCurrentAndTargetValue (juce::jlimit (0.0f, 0.95f,
                                                             feedbackParameter->load() * 0.01f));
    smoothedWow.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f,
                                                        wowParameter->load() * 0.01f));
    smoothedTone.setCurrentAndTargetValue (toneParameter->load());
    smoothedDrive.setCurrentAndTargetValue (driveParameter->load());
    // A session saved with bypass engaged starts dry, so the first block does
    // not fade down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    wowPhase = 0.0;
    flutterPhase = 0.0;
    controlCounter = 0;

    updateFeedbackFilters (juce::jmax (1.0, sampleRate));

    for (auto& channelFilters : feedbackFilters)
        for (auto& filter : channelFilters)
            filter.reset();
}

void MyFirstTapeEchoAudioProcessor::releaseResources()
{
}

bool MyFirstTapeEchoAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstTapeEchoAudioProcessor::updateFeedbackFilters (double sampleRate) noexcept
{
    const auto highPass = waives::dsp::highPass (sampleRate, 60.0, 0.707);
    const auto lowPass = waives::dsp::lowPass (sampleRate,
                                               (double) juce::jmax (100.0f, smoothedTone.getCurrentValue()),
                                               0.707);

    for (auto& channelFilters : feedbackFilters)
    {
        channelFilters[0].setCoefficients (highPass);
        channelFilters[1].setCoefficients (lowPass);
    }
}

//==============================================================================
void MyFirstTapeEchoAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstTapeEchoAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstTapeEchoAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedTime.setTargetValue (timeParameter->load());
    smoothedFeedback.setTargetValue (juce::jlimit (0.0f, 0.95f, feedbackParameter->load() * 0.01f));
    smoothedWow.setTargetValue (juce::jlimit (0.0f, 1.0f, wowParameter->load() * 0.01f));
    smoothedTone.setTargetValue (toneParameter->load());
    smoothedDrive.setTargetValue (driveParameter->load());
    smoothedWet.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto feedback = smoothedFeedback.getNextValue();
        const auto wowAmount = smoothedWow.getNextValue();
        const auto driveDb = smoothedDrive.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();

        const auto baseDelaySamples = (float) ((double) smoothedTime.getNextValue()
                                               * 0.001 * sampleRate);

        const auto driveGain = juce::Decibels::decibelsToGain (driveDb);
        const auto saturating = driveDb > 0.01f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto channelIndex = juce::jlimit (0, 1, channel);
            const auto phaseOffset = channelIndex == 0 ? 0.0 : 0.25;

            const auto wowLfo = std::sin (twoPi * (wowPhase + phaseOffset));
            const auto flutterLfo = std::sin (twoPi * (flutterPhase + phaseOffset));

            const auto modulation = (float) (maximumWowFraction * (double) wowAmount
                                             * (wowLfo + flutterShareOfWow * flutterLfo));
            const auto delaySamples = juce::jmax (2.0f, baseDelaySamples * (1.0f + modulation));

            const auto dry = buffer.getSample (channel, sample);
            const auto delayed = delayLine.read (channelIndex, delaySamples);

            // Saturation and tone shaping live in the feedback path only: the
            // first repeat stays at unity, later repeats decay and darken.
            auto shaped = delayed;

            if (saturating)
                shaped = std::tanh (shaped * driveGain) / driveGain;

            shaped = feedbackFilters[(size_t) channelIndex][0].processSample (shaped);
            shaped = feedbackFilters[(size_t) channelIndex][1].processSample (shaped);

            delayLine.write (channelIndex, std::clamp (dry + feedback * shaped, -4.0f, 4.0f));

            // Output trims the echo, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample, dry * (1.0f - wet) + delayed * wet * outputGain);
        }

        delayLine.advance();

        wowPhase += wowRateHz / sampleRate;

        if (wowPhase >= 1.0)
            wowPhase -= 1.0;

        flutterPhase += flutterRateHz / sampleRate;

        if (flutterPhase >= 1.0)
            flutterPhase -= 1.0;

        if (++controlCounter >= controlBlockSize)
        {
            controlCounter = 0;
            updateFeedbackFilters (sampleRate);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstTapeEchoAudioProcessor::createEditor()
{
    return new MyFirstTapeEchoAudioProcessorEditor (*this);
}

bool MyFirstTapeEchoAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstTapeEchoAudioProcessor::getName() const
{
    return "MyFirstTapeEcho";
}

bool MyFirstTapeEchoAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstTapeEchoAudioProcessor::producesMidi() const { return false; }
bool MyFirstTapeEchoAudioProcessor::isMidiEffect() const { return false; }

// The feedback path keeps echoing after the input stops; the host uses this to
// keep rendering the tail instead of cutting it off.
double MyFirstTapeEchoAudioProcessor::getTailLengthSeconds() const { return 10.0; }

//==============================================================================
int MyFirstTapeEchoAudioProcessor::getNumPrograms() { return 1; }
int MyFirstTapeEchoAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstTapeEchoAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstTapeEchoAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstTapeEchoAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstTapeEchoAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstTapeEchoAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstTapeEchoAudioProcessor();
}
