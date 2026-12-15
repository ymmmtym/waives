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
        // Pick the unit after rounding so "999.6 Hz" never prints as
        // "1000 Hz", which would parse back and print as "1.0 kHz".
        const auto rounded = std::round (hertz);

        return rounded >= 1000.0f ? juce::String (rounded / 1000.0f, 1) + " kHz"
                                  : juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstKaraokeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::mode, versionHint }, "Mode",
        juce::StringArray { "Remove centre", "Isolate centre" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::center, versionHint }, "Centre",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCut, versionHint }, "Low cut",
        makeLogRange (20.0f, 2000.0f, 200.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCut, versionHint }, "High cut",
        makeLogRange (1000.0f, 20000.0f, 5000.0f), 8000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstKaraokeAudioProcessor::MyFirstKaraokeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    modeParameter    = apvts.getRawParameterValue (ParamIDs::mode);
    centerParameter  = apvts.getRawParameterValue (ParamIDs::center);
    lowCutParameter  = apvts.getRawParameterValue (ParamIDs::lowCut);
    highCutParameter = apvts.getRawParameterValue (ParamIDs::highCut);
    widthParameter   = apvts.getRawParameterValue (ParamIDs::width);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstKaraokeAudioProcessor::~MyFirstKaraokeAudioProcessor() = default;

//==============================================================================
void MyFirstKaraokeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedCenter.reset (sampleRate, smoothingSeconds);
    smoothedWidth.reset (sampleRate, smoothingSeconds);
    smoothedOutput.reset (sampleRate, smoothingSeconds);
    smoothedLowCut.reset (sampleRate, smoothingSeconds);
    smoothedHighCut.reset (sampleRate, smoothingSeconds);
    smoothedIsolate.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedCenter.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 1.0f, centerParameter->load() * 0.01f));
    smoothedWidth.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedOutput.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedLowCut.setCurrentAndTargetValue (lowCutParameter->load());
    smoothedHighCut.setCurrentAndTargetValue (highCutParameter->load());
    smoothedIsolate.setCurrentAndTargetValue (modeParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    centreBand.prepare (sampleRate);
    centreBand.setParameters ((double) lowCutParameter->load(),
                              (double) highCutParameter->load());
}

void MyFirstKaraokeAudioProcessor::releaseResources()
{
}

bool MyFirstKaraokeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstKaraokeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstKaraokeAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstKaraokeAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedCenter.setTargetValue (
        juce::jlimit (0.0f, 1.0f, centerParameter->load() * 0.01f));
    smoothedWidth.setTargetValue (
        juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedOutput.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedLowCut.setTargetValue (lowCutParameter->load());
    smoothedHighCut.setTargetValue (highCutParameter->load());
    smoothedIsolate.setTargetValue (modeParameter->load() > 0.5f ? 1.0f : 0.0f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // A mono stream has no side signal, so only the centre path is meaningful.
    const auto stereo = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto lowCut  = smoothedLowCut.getNextValue();
        const auto highCut = smoothedHighCut.getNextValue();
        const auto center  = smoothedCenter.getNextValue();
        const auto width   = smoothedWidth.getNextValue();
        const auto gain    = smoothedOutput.getNextValue();
        const auto isolate = smoothedIsolate.getNextValue();
        const auto wet     = smoothedWet.getNextValue();

        if (sample % retuneInterval == 0)
            centreBand.setParameters ((double) lowCut, (double) highCut);

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = stereo ? buffer.getSample (1, sample) : dryLeft;

        const auto mid  = 0.5f * (dryLeft + dryRight);
        const auto side = stereo ? 0.5f * (dryLeft - dryRight) : 0.0f;

        const auto centerSignal = centreBand.processSample (mid);

        const auto midRemoved  = mid - center * centerSignal;
        const auto midIsolated = center * centerSignal;
        const auto midOut  = midRemoved + isolate * (midIsolated - midRemoved);
        const auto sideOut = (1.0f - isolate) * width * side;

        auto outLeft  = gain * (midOut + sideOut);
        auto outRight = gain * (midOut - sideOut);

        // A unity setting has to stay bit-exact, and the mid/side round trip
        // does not: 0.5 * (l + r) + 0.5 * (l - r) rounds in float.
        if (isolate <= 0.0f && center <= 0.0f
            && std::abs (width - 1.0f) <= 1.0e-6f
            && std::abs (gain - 1.0f) <= 1.0e-6f)
        {
            outLeft  = dryLeft;
            outRight = dryRight;
        }

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (stereo)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstKaraokeAudioProcessor::createEditor()
{
    return new MyFirstKaraokeAudioProcessorEditor (*this);
}

bool MyFirstKaraokeAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstKaraokeAudioProcessor::getName() const
{
    return "MyFirstKaraoke";
}

bool MyFirstKaraokeAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstKaraokeAudioProcessor::producesMidi() const { return false; }
bool MyFirstKaraokeAudioProcessor::isMidiEffect() const { return false; }
double MyFirstKaraokeAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstKaraokeAudioProcessor::getNumPrograms() { return 1; }
int MyFirstKaraokeAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstKaraokeAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstKaraokeAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstKaraokeAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstKaraokeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstKaraokeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstKaraokeAudioProcessor();
}
