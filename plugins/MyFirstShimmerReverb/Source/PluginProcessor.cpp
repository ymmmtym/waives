#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr std::array<int, 4> baseDelaySamples { 1499, 1877, 2311, 2749 };

    constexpr double minimumDecaySeconds = 0.4;
    constexpr double maximumDecaySeconds = 20.0;
    constexpr float  maximumFeedback     = 0.9995f;

    // Keeps the FDN output at a sensible level: the network gain is roughly
    // inputGain / (1 - feedback), so a small injection is enough.
    constexpr float inputGain = 0.06f;

    constexpr double maximumPredelayMs   = 200.0;
    constexpr double shimmerWindowMs     = 50.0;
    constexpr double shimmerMinDelayMs   = 5.0;

    juce::String formatMilliseconds (float value, int) { return juce::String (value, 1) + " ms"; }
    juce::String formatSeconds (float value, int)      { return juce::String (value, 2) + " s"; }
    juce::String formatPercent (float value, int)      { return juce::String (value, 0) + " %"; }
    juce::String formatDecibels (float value, int)     { return juce::String (value, 1) + " dB"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstShimmerReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::predelay, versionHint }, "Pre-delay",
        juce::NormalisableRange<float> { 0.0f, (float) maximumPredelayMs, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        juce::NormalisableRange<float> { (float) minimumDecaySeconds,
                                         (float) maximumDecaySeconds, 0.01f, 0.4f }, 3.0f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shimmer, versionHint }, "Shimmer",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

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

MyFirstShimmerReverbAudioProcessor::MyFirstShimmerReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    predelayParameter = apvts.getRawParameterValue (ParamIDs::predelay);
    decayParameter    = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter  = apvts.getRawParameterValue (ParamIDs::damping);
    shimmerParameter  = apvts.getRawParameterValue (ParamIDs::shimmer);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstShimmerReverbAudioProcessor::~MyFirstShimmerReverbAudioProcessor() = default;

//==============================================================================
void MyFirstShimmerReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto safeRate = juce::jmax (1.0, sampleRate);

    preDelayLine.prepare (1, (int) std::ceil (maximumPredelayMs * 0.001 * safeRate) + 8);

    const auto maximumLineLength = (int) std::ceil (baseDelaySamples.back() * safeRate / 48000.0);
    fdnLines.prepare (numLines, maximumLineLength + 8);

    shimmerLine.prepare (1, (int) std::ceil ((shimmerMinDelayMs + shimmerWindowMs + 1.0)
                                             * 0.001 * safeRate) + 8);

    constexpr double rampSeconds = 0.02;

    for (auto* smoother : { &smoothedWet, &smoothedOutputGain, &smoothedPredelay,
                            &smoothedDecay, &smoothedDampingCoefficient, &smoothedShimmer })
        smoother->reset (safeRate, rampSeconds);

    const auto predelaySamples = juce::jlimit (1.0f, (float) preDelayLine.getCapacity() - 2.0f,
                                               predelayParameter->load() * 0.001f * (float) safeRate);
    const auto dampingHz = juce::jlimit (200.0f, juce::jmin (18000.0f, (float) safeRate * 0.45f),
                                         20000.0f * std::pow (0.04f, dampingParameter->load() * 0.01f));

    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedPredelay.setCurrentAndTargetValue (predelaySamples);
    smoothedDecay.setCurrentAndTargetValue ((float) juce::jlimit (minimumDecaySeconds,
                                                                  maximumDecaySeconds,
                                                                  (double) decayParameter->load()));
    smoothedDampingCoefficient.setCurrentAndTargetValue (
        (float) std::exp (-2.0 * juce::MathConstants<double>::pi * dampingHz / safeRate));
    smoothedShimmer.setCurrentAndTargetValue (shimmerParameter->load() * 0.01f);

    dampingState.fill (0.0f);
    shimmerPhase = 0.0;
    lastRetuneDecay = -1.0f;

    preDelayLine.reset();
    fdnLines.reset();
    shimmerLine.reset();

    retune (safeRate, smoothedDecay.getCurrentValue());
    lastRetuneDecay = smoothedDecay.getCurrentValue();
}

void MyFirstShimmerReverbAudioProcessor::releaseResources()
{
}

bool MyFirstShimmerReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstShimmerReverbAudioProcessor::retune (double sampleRate, float decaySeconds)
{
    const auto scale = (float) (sampleRate / 48000.0);
    const auto capacity = (float) fdnLines.getCapacity();
    const auto decay = (double) juce::jlimit ((float) minimumDecaySeconds,
                                              (float) maximumDecaySeconds,
                                              decaySeconds);

    float sum = 0.0f;

    for (int line = 0; line < numLines; ++line)
    {
        lineLengths[(size_t) line] = juce::jlimit (2.0f, capacity - 2.0f,
                                                   (float) baseDelaySamples[(size_t) line] * scale);

        // RT60: the per-line gain that leaves 10^-3 of the energy after decay.
        const auto gain = std::pow (10.0, -3.0 * (double) lineLengths[(size_t) line]
                                              / (decay * sampleRate));
        feedbackGains[(size_t) line] = juce::jmin (maximumFeedback, (float) gain);
        sum += feedbackGains[(size_t) line];
    }

    meanFeedbackGain = sum / (float) numLines;
}

//==============================================================================
void MyFirstShimmerReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstShimmerReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstShimmerReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    const auto predelaySamples = juce::jlimit (1.0f, (float) preDelayLine.getCapacity() - 2.0f,
                                               predelayParameter->load() * 0.001f * (float) sampleRate);
    const auto dampingHz = juce::jlimit (200.0f, juce::jmin (18000.0f, (float) sampleRate * 0.45f),
                                         20000.0f * std::pow (0.04f, dampingParameter->load() * 0.01f));

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedPredelay.setTargetValue (predelaySamples);
    smoothedDecay.setTargetValue ((float) juce::jlimit (minimumDecaySeconds, maximumDecaySeconds,
                                                        (double) decayParameter->load()));
    smoothedDampingCoefficient.setTargetValue (
        (float) std::exp (-2.0 * juce::MathConstants<double>::pi * dampingHz / sampleRate));
    smoothedShimmer.setTargetValue (shimmerParameter->load() * 0.01f);

    // Once the bypass fade has reached dry nothing can be heard, so skip the
    // network instead of running four feedback lines and a shifter for silence.
    if (bypassed && smoothedWet.getCurrentValue() <= 1.0e-6f)
        return;

    const auto currentDecay = smoothedDecay.skip (numSamples);

    if (std::abs (currentDecay - lastRetuneDecay) > 0.001f)
    {
        retune (sampleRate, currentDecay);
        lastRetuneDecay = currentDecay;
    }

    const auto spanSamples = juce::jmax (16.0, shimmerWindowMs * 0.001 * sampleRate);
    const auto minimumDelaySamples = shimmerMinDelayMs * 0.001 * sampleRate;
    const auto householderScale = 2.0f / (float) numLines;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wetMix      = smoothedWet.getNextValue();
        const auto outputGain  = smoothedOutputGain.getNextValue();
        const auto predelay    = smoothedPredelay.getNextValue();
        const auto dampCoeff   = smoothedDampingCoefficient.getNextValue();
        const auto shimmer     = smoothedShimmer.getNextValue();

        float input = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            input += buffer.getSample (channel, sample);

        input /= (float) numChannels;

        preDelayLine.write (0, input);
        const auto delayed = preDelayLine.read (0, predelay);
        preDelayLine.advance();

        // Two taps half a window apart, crossfaded with the same trapezoid as
        // the pitch shifter. The delay walks towards the write head (ratio 2),
        // which plays the previous tail back an octave higher.
        const auto phaseA = shimmerPhase;
        const auto phaseB = phaseA < 0.5 ? phaseA + 0.5 : phaseA - 0.5;
        const auto delayA = minimumDelaySamples + phaseA * spanSamples;
        const auto delayB = minimumDelaySamples + phaseB * spanSamples;

        const auto gainA = phaseA < 0.25 ? phaseA / 0.25
                         : phaseA < 0.75 ? 1.0
                                         : (1.0 - phaseA) / 0.25;
        const auto gainB = 1.0 - gainA;

        const auto shifted = (float) (gainA * (double) shimmerLine.read (0, (float) delayA)
                                      + gainB * (double) shimmerLine.read (0, (float) delayB));

        // Normalise by (1 - feedback) so the shimmer loop stays below unity at
        // any decay, then bound the injected signal against transients.
        const auto shimmerGain = shimmer * 0.5f * (1.0f - meanFeedbackGain) / inputGain;
        const auto fdnInput = delayed + juce::jlimit (-8.0f, 8.0f, shimmerGain * shifted);

        float damped[numLines];
        float sum = 0.0f;

        for (int line = 0; line < numLines; ++line)
        {
            const auto value = fdnLines.read (line, lineLengths[(size_t) line]);
            auto& state = dampingState[(size_t) line];
            state = dampCoeff * state + (1.0f - dampCoeff) * value;
            damped[line] = state;
            sum += state;
        }

        // Householder reflection: orthogonal, so the four lines are mixed
        // without changing their energy.
        for (int line = 0; line < numLines; ++line)
        {
            const auto reflected = damped[line] - householderScale * sum;
            fdnLines.write (line, inputGain * fdnInput + feedbackGains[(size_t) line] * reflected);
        }

        fdnLines.advance();

        const auto wetLeft  = 0.5f * (damped[0] + damped[2]);
        const auto wetRight = 0.5f * (damped[1] + damped[3]);

        shimmerLine.write (0, 0.5f * (wetLeft + wetRight));
        shimmerLine.advance();

        shimmerPhase += (1.0 - 2.0) / spanSamples;

        if (shimmerPhase < 0.0)
            shimmerPhase += 1.0;
        else if (shimmerPhase >= 1.0)
            shimmerPhase -= 1.0;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = numChannels == 1 ? 0.5f * (wetLeft + wetRight)
                                                    : (channel == 0 ? wetLeft : wetRight);

            buffer.setSample (channel, sample, dry + wetMix * (wetSample * outputGain - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstShimmerReverbAudioProcessor::createEditor()
{
    return new MyFirstShimmerReverbAudioProcessorEditor (*this);
}

bool MyFirstShimmerReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstShimmerReverbAudioProcessor::getName() const
{
    return "MyFirstShimmerReverb";
}

bool MyFirstShimmerReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstShimmerReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstShimmerReverbAudioProcessor::isMidiEffect() const { return false; }

double MyFirstShimmerReverbAudioProcessor::getTailLengthSeconds() const { return 25.0; }

//==============================================================================
int MyFirstShimmerReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstShimmerReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstShimmerReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstShimmerReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstShimmerReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstShimmerReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstShimmerReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstShimmerReverbAudioProcessor();
}
