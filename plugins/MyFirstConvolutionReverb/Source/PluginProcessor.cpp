#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatSeconds (float seconds, int)      { return juce::String (seconds, 2) + " s"; }
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (juce::roundToInt (milliseconds)) + " ms";
    }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 1000.0f)
            return juce::String (hertz / 1000.0f, 1) + " kHz";

        return juce::String (juce::roundToInt (hertz)) + " Hz";
    }

    // The display switches to kHz, so the parser has to undo that scale or
    // "1.2 kHz" comes back as 1.2 Hz.
    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.containsIgnoreCase ("k"))
            return trimmed.getFloatValue() * 1000.0f;

        return trimmed.getFloatValue();
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    constexpr double rampSeconds = 0.02;
    constexpr float  twoPi = juce::MathConstants<float>::twoPi;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstConvolutionReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Size",
        juce::NormalisableRange<float> { 0.2f, 2.0f, 0.01f }, 1.2f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        juce::NormalisableRange<float> { 0.2f, 6.0f, 0.05f }, 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 1000.0f, 18000.0f, 10.0f }, 8000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::predelay, versionHint }, "Pre-delay",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 1.0f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstConvolutionReverbAudioProcessor::MyFirstConvolutionReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sizeParameter     = apvts.getRawParameterValue (ParamIDs::size);
    decayParameter    = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter  = apvts.getRawParameterValue (ParamIDs::damping);
    predelayParameter = apvts.getRawParameterValue (ParamIDs::predelay);
    widthParameter    = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstConvolutionReverbAudioProcessor::~MyFirstConvolutionReverbAudioProcessor()
{
    stopTimer();
}

//==============================================================================
void MyFirstConvolutionReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    wetBuffer.setSize (2, juce::jmax (1, samplesPerBlock), false, false, true);
    wetBuffer.clear();

    smoothedWidth.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedWidth.setCurrentAndTargetValue (widthParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // Load the IR before prepare() so the very first process() call already
    // convolves instead of passing the dry signal through.
    lastImpulseRate = sampleRate;
    auto impulse = buildImpulseResponse();
    convolution.loadImpulseResponse (std::move (impulse), sampleRate,
                                     juce::dsp::Convolution::Stereo::yes,
                                     juce::dsp::Convolution::Trim::no,
                                     juce::dsp::Convolution::Normalise::no);

    juce::dsp::ProcessSpec spec { sampleRate,
                                  (juce::uint32) juce::jmax (1, samplesPerBlock),
                                  2 };
    convolution.prepare (spec);
    convolution.reset();

    lastImpulseSize     = sizeParameter->load();
    lastImpulseDecay    = decayParameter->load();
    lastImpulseDamping  = dampingParameter->load();
    lastImpulsePredelay = predelayParameter->load();

    prepared.store (true, std::memory_order_relaxed);
    startTimerHz (4);
}

void MyFirstConvolutionReverbAudioProcessor::releaseResources()
{
    stopTimer();
    prepared.store (false, std::memory_order_relaxed);
    convolution.reset();
}

bool MyFirstConvolutionReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
juce::AudioBuffer<float> MyFirstConvolutionReverbAudioProcessor::buildImpulseResponse() const
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto sizeSeconds = sizeParameter->load();
    const auto decaySeconds = juce::jmax (0.05f, decayParameter->load());
    const auto dampingHz = dampingParameter->load();
    const auto predelaySeconds = predelayParameter->load() * 0.001f;

    const auto lengthSamples = juce::jmax (1, (int) std::round ((sizeSeconds + predelaySeconds) * sampleRate));
    const auto predelaySamples = juce::jmax (0, (int) std::round (predelaySeconds * sampleRate));

    juce::AudioBuffer<float> impulse (2, lengthSamples);
    impulse.clear();

    waives::dsp::Noise leftNoise;
    waives::dsp::Noise rightNoise;
    leftNoise.seed (0x1234567u);
    rightNoise.seed (0x89abcdefu);

    // One-pole lowpass on the noise: the tail loses its high end as the
    // damping frequency comes down, which is what a real room does.
    const auto smoothing = std::exp (-twoPi * dampingHz / (float) sampleRate);
    const auto decayScale = 6.90775527898f / decaySeconds;   // ln(1000) = 60 dB
    const auto fadeSamples = juce::jmax (1, (int) (0.002 * sampleRate));

    float leftState = 0.0f;
    float rightState = 0.0f;

    for (int i = predelaySamples; i < lengthSamples; ++i)
    {
        const auto offset = i - predelaySamples;
        const auto seconds = (float) offset / (float) sampleRate;
        const auto fade = offset < fadeSamples
                              ? (float) offset / (float) fadeSamples
                              : 1.0f;
        const auto envelope = std::exp (-decayScale * seconds) * fade;

        leftState  = (1.0f - smoothing) * leftNoise.next()  + smoothing * leftState;
        rightState = (1.0f - smoothing) * rightNoise.next() + smoothing * rightState;

        impulse.setSample (0, i, leftState * envelope);
        impulse.setSample (1, i, rightState * envelope);
    }

    // Unit energy keeps the wet level steady when Size or Decay changes.
    double energy = 0.0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < lengthSamples; ++i)
        {
            const auto sample = impulse.getSample (channel, i);
            energy += (double) sample * (double) sample;
        }

    if (energy > 0.0)
        impulse.applyGain ((float) std::sqrt (1.0 / energy));

    return impulse;
}

void MyFirstConvolutionReverbAudioProcessor::regenerateImpulse()
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    auto impulse = buildImpulseResponse();
    convolution.loadImpulseResponse (std::move (impulse), sampleRate,
                                     juce::dsp::Convolution::Stereo::yes,
                                     juce::dsp::Convolution::Trim::no,
                                     juce::dsp::Convolution::Normalise::no);

    lastImpulseSize     = sizeParameter->load();
    lastImpulseDecay    = decayParameter->load();
    lastImpulseDamping  = dampingParameter->load();
    lastImpulsePredelay = predelayParameter->load();
    lastImpulseRate     = sampleRate;
}

void MyFirstConvolutionReverbAudioProcessor::timerCallback()
{
    if (! prepared.load (std::memory_order_relaxed))
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    if (std::abs (sizeParameter->load() - lastImpulseSize) > 1.0e-4f
        || std::abs (decayParameter->load() - lastImpulseDecay) > 1.0e-4f
        || std::abs (dampingParameter->load() - lastImpulseDamping) > 1.0e-2f
        || std::abs (predelayParameter->load() - lastImpulsePredelay) > 1.0e-4f
        || std::abs (sampleRate - lastImpulseRate) > 0.5)
    {
        regenerateImpulse();
    }
}

//==============================================================================
void MyFirstConvolutionReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstConvolutionReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstConvolutionReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                              bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0 || ! prepared.load (std::memory_order_relaxed))
        return;

    if (wetBuffer.getNumSamples() < numSamples)
        return;

    if (numChannels == 1)
    {
        wetBuffer.copyFrom (0, 0, buffer, 0, 0, numSamples);
        wetBuffer.copyFrom (1, 0, buffer, 0, 0, numSamples);
    }
    else
    {
        wetBuffer.copyFrom (0, 0, buffer, 0, 0, numSamples);
        wetBuffer.copyFrom (1, 0, buffer, 1, 0, numSamples);
    }

    juce::dsp::AudioBlock<float> wetBlock (wetBuffer.getArrayOfWritePointers(), 2,
                                           (size_t) numSamples);
    juce::dsp::ProcessContextReplacing<float> context (wetBlock);
    convolution.process (context);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedWidth.setTargetValue (widthParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto width = smoothedWidth.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        const auto mid = (wetBuffer.getSample (0, sample) + wetBuffer.getSample (1, sample)) * 0.5f;
        const auto side = (wetBuffer.getSample (0, sample) - wetBuffer.getSample (1, sample))
                          * 0.5f * width;

        if (numChannels == 1)
        {
            const auto dry = buffer.getSample (0, sample);
            buffer.setSample (0, sample, mid * wet + dry * (1.0f - wet));
        }
        else
        {
            const auto wetLeft  = mid + side;
            const auto wetRight = mid - side;

            buffer.setSample (0, sample, wetLeft * wet + buffer.getSample (0, sample) * (1.0f - wet));
            buffer.setSample (1, sample, wetRight * wet + buffer.getSample (1, sample) * (1.0f - wet));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstConvolutionReverbAudioProcessor::createEditor()
{
    return new MyFirstConvolutionReverbAudioProcessorEditor (*this);
}

bool MyFirstConvolutionReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstConvolutionReverbAudioProcessor::getName() const
{
    return "MyFirstConvolutionReverb";
}

bool MyFirstConvolutionReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstConvolutionReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstConvolutionReverbAudioProcessor::isMidiEffect() const { return false; }
double MyFirstConvolutionReverbAudioProcessor::getTailLengthSeconds() const
{
    return (double) sizeParameter->load() + (double) predelayParameter->load() * 0.001;
}

//==============================================================================
int MyFirstConvolutionReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstConvolutionReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstConvolutionReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstConvolutionReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstConvolutionReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstConvolutionReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstConvolutionReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstConvolutionReverbAudioProcessor();
}
