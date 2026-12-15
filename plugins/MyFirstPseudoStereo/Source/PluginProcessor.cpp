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
        return juce::String (milliseconds, 2) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "20 ms" also ends in "s", so the millisecond branch has to come first.
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 1) + " Hz"; }
    float parseHertz (const juce::String& text)  { return text.trim().getFloatValue(); }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    constexpr double maximumDelayMs = 30.0;
    constexpr double minimumDelayMs = 0.5;

    float delaySamplesFor (float milliseconds, double sampleRate) noexcept
    {
        const auto clamped = juce::jlimit (minimumDelayMs, maximumDelayMs, (double) milliseconds);

        return (float) juce::jmax (1.0, clamped * 0.001 * juce::jmax (1.0, sampleRate));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPseudoStereoAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::delay, versionHint }, "Delay",
        makeLogRange ((float) minimumDelayMs, (float) maximumDelayMs, 8.0f), 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCut, versionHint }, "Low Cut",
        makeLogRange (20.0f, 1000.0f, 200.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstPseudoStereoAudioProcessor::MyFirstPseudoStereoAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    delayParameter  = apvts.getRawParameterValue (ParamIDs::delay);
    widthParameter  = apvts.getRawParameterValue (ParamIDs::width);
    lowCutParameter = apvts.getRawParameterValue (ParamIDs::lowCut);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPseudoStereoAudioProcessor::~MyFirstPseudoStereoAudioProcessor() = default;

//==============================================================================
void MyFirstPseudoStereoAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto capacity = (int) std::ceil (maximumDelayMs * 0.001 * juce::jmax (1.0, sampleRate)) + 8;
    delayLine.prepare (1, capacity);
    delayLine.reset();

    constexpr double rampSeconds = 0.02;

    smoothedDelay.reset (sampleRate, rampSeconds);
    smoothedWidth.reset (sampleRate, rampSeconds);
    smoothedMix.reset (sampleRate, rampSeconds);

    smoothedDelay.setCurrentAndTargetValue (delaySamplesFor (delayParameter->load(), sampleRate));
    smoothedWidth.setCurrentAndTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    // A session saved with the bypass engaged starts dry.
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    highPass.reset();
    updateHighPass (sampleRate);
}

void MyFirstPseudoStereoAudioProcessor::releaseResources()
{
}

void MyFirstPseudoStereoAudioProcessor::updateHighPass (double sampleRate)
{
    highPass.setCoefficients (waives::dsp::highPass (sampleRate,
                                                     (double) lowCutParameter->load(),
                                                     juce::MathConstants<double>::sqrt2 * 0.5));
}

bool MyFirstPseudoStereoAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstPseudoStereoAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPseudoStereoAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstPseudoStereoAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    // A widener needs a second channel to put the side into.
    if (numSamples <= 0 || numChannels < 2)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMix.setTargetValue (bypassed ? 0.0f
                                         : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedDelay.setTargetValue (delaySamplesFor (delayParameter->load(), sampleRate));

    updateHighPass (sampleRate);

    auto* left  = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto leftIn  = left[sample];
        const auto rightIn = right[sample];

        delayLine.write (0, highPass.processSample (0.5f * (leftIn + rightIn)));
        const auto delayed = delayLine.read (0, smoothedDelay.getNextValue());
        delayLine.advance();

        const auto side = delayed * smoothedWidth.getNextValue() * smoothedMix.getNextValue();

        left[sample]  = leftIn + side;
        right[sample] = rightIn - side;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPseudoStereoAudioProcessor::createEditor()
{
    return new MyFirstPseudoStereoAudioProcessorEditor (*this);
}

bool MyFirstPseudoStereoAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPseudoStereoAudioProcessor::getName() const { return "MyFirstPseudoStereo"; }

bool MyFirstPseudoStereoAudioProcessor::acceptsMidi() const   { return false; }
bool MyFirstPseudoStereoAudioProcessor::producesMidi() const  { return false; }
bool MyFirstPseudoStereoAudioProcessor::isMidiEffect() const  { return false; }

double MyFirstPseudoStereoAudioProcessor::getTailLengthSeconds() const
{
    return maximumDelayMs * 0.001;
}

//==============================================================================
int MyFirstPseudoStereoAudioProcessor::getNumPrograms() { return 1; }
int MyFirstPseudoStereoAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstPseudoStereoAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstPseudoStereoAudioProcessor::getProgramName (int) { return {}; }
void MyFirstPseudoStereoAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPseudoStereoAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void MyFirstPseudoStereoAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPseudoStereoAudioProcessor();
}
