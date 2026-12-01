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
        // The unit is chosen after rounding: 0.9999 Hz would print as
        // "1000 mHz", which parses back as 1 Hz and prints as "1.00 Hz".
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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    // A short base delay keeps the chorus tight; the swing is how far the LFO
    // may pull the tap away from it.
    constexpr double baseDelayMs = 12.0;
    constexpr double maximumSwingMs = 8.0;

    // Room for the base delay plus the full swing, plus interpolation slack.
    constexpr double maximumDelayMs = baseDelayMs + maximumSwingMs + 1.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstChorusAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.05f, 8.0f, 0.6f), 0.6f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 90.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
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

MyFirstChorusAudioProcessor::MyFirstChorusAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter     = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter    = apvts.getRawParameterValue (ParamIDs::depth);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstChorusAudioProcessor::~MyFirstChorusAudioProcessor() = default;

//==============================================================================
void MyFirstChorusAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (maximumDelayMs * 0.001 * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (juce::jmax (1, getTotalNumOutputChannels()), capacity);

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedFeedback.reset (sampleRate, rampSeconds);
    smoothedRate.reset (sampleRate, rampSeconds);
    smoothedDepth.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedFeedback.setCurrentAndTargetValue (feedbackParameter->load() * 0.01f);
    smoothedRate.setCurrentAndTargetValue (rateParameter->load());
    smoothedDepth.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f));

    lfoPhase = 0.0;
}

void MyFirstChorusAudioProcessor::releaseResources()
{
}

bool MyFirstChorusAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstChorusAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstChorusAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstChorusAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    smoothedFeedback.setTargetValue (juce::jlimit (0.0f, 0.9f, feedbackParameter->load() * 0.01f));
    smoothedRate.setTargetValue (rateParameter->load());
    smoothedDepth.setTargetValue (juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f));

    const auto baseDelaySamples = (float) (baseDelayMs * 0.001 * sampleRate);
    const auto swingSamples = (float) (maximumSwingMs * 0.001 * sampleRate);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto feedback = smoothedFeedback.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto rate = smoothedRate.getNextValue();
        const auto depth = smoothedDepth.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            // Quadrature LFO: the right tap lags the left by a quarter cycle,
            // which is what turns a mono source into a wide one.
            const auto channelPhase = lfoPhase + (channel == 0 ? 0.0 : 0.25);
            const auto lfo = 0.5 + 0.5 * std::sin (2.0 * juce::MathConstants<double>::pi
                                                   * (channelPhase - std::floor (channelPhase)));
            const auto delaySamples = baseDelaySamples + depth * swingSamples * (float) lfo;

            const auto dry = buffer.getSample (channel, sample);
            const auto played = delayLine.read (channel, delaySamples);

            // Read before writing so a delay of d is exactly d samples, and
            // clamp the feedback path so a hot input cannot run away.
            delayLine.write (channel, std::clamp (dry + feedback * played, -4.0f, 4.0f));

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + played * wet * outputGain);
        }

        delayLine.advance();

        lfoPhase += rate / sampleRate;

        if (lfoPhase >= 1.0)
            lfoPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstChorusAudioProcessor::createEditor()
{
    return new MyFirstChorusAudioProcessorEditor (*this);
}

bool MyFirstChorusAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstChorusAudioProcessor::getName() const
{
    return "MyFirstChorus";
}

bool MyFirstChorusAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstChorusAudioProcessor::producesMidi() const { return false; }
bool MyFirstChorusAudioProcessor::isMidiEffect() const { return false; }

// The feedback path keeps ringing after the input stops; one second covers the
// longest delay the LFO can reach at the top of the feedback range.
double MyFirstChorusAudioProcessor::getTailLengthSeconds() const { return 1.0; }

//==============================================================================
int MyFirstChorusAudioProcessor::getNumPrograms() { return 1; }
int MyFirstChorusAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstChorusAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstChorusAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstChorusAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstChorusAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstChorusAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstChorusAudioProcessor();
}
