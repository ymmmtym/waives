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
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 2) + " Hz"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        const auto rounded = std::round (milliseconds * 100.0f) / 100.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 2) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    constexpr float maximumDepthMs = 5.0f;
    constexpr float maximumManualMs = 5.0f;
    constexpr float maximumDelayMs = maximumDepthMs + maximumManualMs;

    // Feedback is clamped so a hot input cannot push the delay line to infinity.
    constexpr float maximumFeedback = 0.95f;
    constexpr float feedbackCeiling = 4.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFlangerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.05f, 5.0f, 0.5f), 0.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::manual, versionHint }, "Manual",
        makeLogRange (0.5f, 5.0f, 2.0f), 3.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { -95.0f, 95.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::stereo, versionHint }, "Stereo", true));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFlangerAudioProcessor::MyFirstFlangerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter     = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter    = apvts.getRawParameterValue (ParamIDs::depth);
    manualParameter   = apvts.getRawParameterValue (ParamIDs::manual);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    stereoParameter   = apvts.getRawParameterValue (ParamIDs::stereo);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFlangerAudioProcessor::~MyFirstFlangerAudioProcessor() = default;

//==============================================================================
void MyFirstFlangerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedRate.reset (sampleRate, rampSeconds);
    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedManual.reset (sampleRate, rampSeconds);
    smoothedFeedback.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedRate.setCurrentAndTargetValue (juce::jmax (0.0f, rateParameter->load()));
    smoothedDepth.setCurrentAndTargetValue (
        juce::jlimit (0.0f, maximumDepthMs, depthParameter->load() * 0.01f * maximumDepthMs));
    smoothedManual.setCurrentAndTargetValue (
        juce::jlimit (0.0f, maximumManualMs, manualParameter->load()));
    smoothedFeedback.setCurrentAndTargetValue (
        juce::jlimit (-maximumFeedback, maximumFeedback, feedbackParameter->load() * 0.01f));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    // Two extra samples keep the interpolated read inside the line.
    const auto samplesNeeded = (int) std::ceil (maximumDelayMs * 0.001 * sampleRate) + 4;

    delayLine.prepare (2, samplesNeeded);
    delayLine.reset();

    lfoPhase = 0.0f;
}

void MyFirstFlangerAudioProcessor::releaseResources()
{
}

bool MyFirstFlangerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFlangerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFlangerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFlangerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto rateHz       = juce::jmax (0.0f, rateParameter->load());
    const auto depthMs      = juce::jlimit (0.0f, maximumDepthMs,
                                            depthParameter->load() * 0.01f * maximumDepthMs);
    const auto manualMs     = juce::jlimit (0.0f, maximumManualMs, manualParameter->load());
    const auto feedback     = juce::jlimit (-maximumFeedback, maximumFeedback,
                                            feedbackParameter->load() * 0.01f);
    const auto mix          = juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);
    const auto stereo       = stereoParameter->load() > 0.5f;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedRate.setTargetValue (rateHz);
    smoothedDepth.setTargetValue (depthMs);
    smoothedManual.setTargetValue (manualMs);
    smoothedFeedback.setTargetValue (feedback);
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto samplesPerMillisecond = (float) (sampleRate * 0.001);
    const auto maxChannels = 2;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        lfoPhase += smoothedRate.getNextValue() / (float) sampleRate;

        if (lfoPhase >= 1.0f)
            lfoPhase -= 1.0f;

        const auto depth = smoothedDepth.getNextValue();
        const auto manual = smoothedManual.getNextValue();
        const auto currentFeedback = smoothedFeedback.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < juce::jmin (numChannels, maxChannels); ++channel)
        {
            // The right channel runs a quarter cycle behind, which is what
            // makes the sweep move across the stereo field.
            const auto offset = stereo && channel == 1 ? 0.25f : 0.0f;
            const auto lfo = 0.5f + 0.5f * std::sin (2.0f * juce::MathConstants<float>::pi
                                                     * (lfoPhase + offset));

            const auto delaySamples = (manual + depth * lfo) * samplesPerMillisecond;
            const auto input = buffer.getSample (channel, sample);
            const auto delayed = delayLine.read (channel, delaySamples);

            delayLine.write (channel, juce::jlimit (-feedbackCeiling, feedbackCeiling,
                                                    input + currentFeedback * delayed));

            const auto processed = input + mix * (delayed - input);
            const auto output = wet * processed + (1.0f - wet) * input;

            buffer.setSample (channel, sample, output);
        }

        delayLine.advance();
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFlangerAudioProcessor::createEditor()
{
    return new MyFirstFlangerAudioProcessorEditor (*this);
}

bool MyFirstFlangerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFlangerAudioProcessor::getName() const
{
    return "MyFirstFlanger";
}

bool MyFirstFlangerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFlangerAudioProcessor::producesMidi() const { return false; }
bool MyFirstFlangerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFlangerAudioProcessor::getTailLengthSeconds() const { return 2.0; }

//==============================================================================
int MyFirstFlangerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFlangerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFlangerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFlangerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFlangerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFlangerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFlangerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFlangerAudioProcessor();
}
