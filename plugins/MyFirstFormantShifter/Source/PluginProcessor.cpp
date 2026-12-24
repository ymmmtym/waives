#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    juce::String formatSemitones (float semitones, int)
    {
        return (semitones > 0.0f ? "+" : "") + juce::String (semitones, 1) + " st";
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // Below this a bin carries no usable phase, so it is zeroed rather than
    // rescaled by a huge factor.
    constexpr float magnitudeFloor = 1.0e-9f;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFormantShifterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shift, versionHint }, "Shift",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")
            .withStringFromValueFunction (formatSemitones)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFormantShifterAudioProcessor::MyFirstFormantShifterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    shiftParameter  = apvts.getRawParameterValue (ParamIDs::shift);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFormantShifterAudioProcessor::~MyFirstFormantShifterAudioProcessor() = default;

//==============================================================================
void MyFirstFormantShifterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    fft = std::make_unique<juce::dsp::FFT> (fftOrder);

    fftData.assign ((size_t) (2 * fftSize), 0.0f);
    magnitude.assign ((size_t) numBins, 0.0f);
    window.resize ((size_t) fftSize);

    double windowSquareTotal = 0.0;

    for (int i = 0; i < fftSize; ++i)
    {
        // Periodic Hann: with 75 % overlap the squared windows sum to a
        // constant, which is what keeps the overlap-add output flat.
        const auto value = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                 * (double) i / (double) fftSize);
        window[(size_t) i] = (float) value;
        windowSquareTotal += value * value;
    }

    overlapNormalisation = (float) (windowSquareTotal / (double) hopSize);

    // The real-only inverse transform may or may not divide by fftSize, so
    // measure the round-trip gain instead of assuming it.
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    fftData[0] = 1.0f;
    fft->performRealOnlyForwardTransform (fftData.data());
    fft->performRealOnlyInverseTransform (fftData.data());

    const auto roundTripGain = fftData[0];
    inverseTransformScale = roundTripGain > 0.0f ? 1.0f / roundTripGain : 1.0f;

    for (auto& state : channels)
    {
        state.ring.assign ((size_t) fftSize, 0.0f);
        state.overlap.assign ((size_t) fftSize, 0.0f);
        state.output.assign ((size_t) (4 * hopSize), 0.0f);
        state.dry.assign ((size_t) latencySamples, 0.0f);
    }

    resetFrames();

    smoothedRatio.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);

    smoothedRatio.setCurrentAndTargetValue (
        std::pow (2.0f, shiftParameter->load() / 12.0f));
    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    frameRatio = smoothedRatio.getCurrentValue();

    setLatencySamples (latencySamples);

    framesPrepared = true;
}

void MyFirstFormantShifterAudioProcessor::releaseResources()
{
}

void MyFirstFormantShifterAudioProcessor::resetFrames() noexcept
{
    for (auto& state : channels)
    {
        std::fill (state.ring.begin(), state.ring.end(), 0.0f);
        std::fill (state.overlap.begin(), state.overlap.end(), 0.0f);
        std::fill (state.output.begin(), state.output.end(), 0.0f);
        std::fill (state.dry.begin(), state.dry.end(), 0.0f);

        state.ringWrite = 0;
        state.pending = 0;
        state.outputRead = 0;
        state.outputWrite = 0;
        state.outputCount = 0;
        state.dryIndex = 0;
    }
}

bool MyFirstFormantShifterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFormantShifterAudioProcessor::pushOutput (int channel, float value) noexcept
{
    auto& state = channels[(size_t) channel];

    // A full queue would mean the output is not being read; dropping the newest
    // hop is better than overwriting audio that has not been written yet.
    if (state.outputCount >= (int) state.output.size())
        return;

    state.output[(size_t) state.outputWrite] = value;
    state.outputWrite = (state.outputWrite + 1) % (int) state.output.size();
    ++state.outputCount;
}

float MyFirstFormantShifterAudioProcessor::popOutput (int channel) noexcept
{
    auto& state = channels[(size_t) channel];

    if (state.outputCount <= 0)
        return 0.0f;

    const auto value = state.output[(size_t) state.outputRead];
    state.outputRead = (state.outputRead + 1) % (int) state.output.size();
    --state.outputCount;

    return value;
}

void MyFirstFormantShifterAudioProcessor::processFrame (int channel, float ratio) noexcept
{
    auto& state = channels[(size_t) channel];
    auto* data = fftData.data();

    for (int i = 0; i < fftSize; ++i)
        data[i] = state.ring[(size_t) ((state.ringWrite + i) % fftSize)] * window[(size_t) i];

    std::fill (data + fftSize, data + 2 * fftSize, 0.0f);

    fft->performRealOnlyForwardTransform (data);

    for (int bin = 0; bin < numBins; ++bin)
    {
        const auto real = data[2 * bin];
        const auto imaginary = data[2 * bin + 1];

        magnitude[(size_t) bin] = std::sqrt (real * real + imaginary * imaginary);
    }

    // Every output bin takes its magnitude from a source bin ratio times lower
    // (or higher) up the spectrum, but keeps its own phase. The partials stay
    // where they were, so the pitch is untouched and only the envelope moves.
    //
    // Squeezing or stretching the envelope this way scales the total energy by
    // ratio, so the amplitude is divided by sqrt(ratio) to keep the level.
    const auto levelCompensation = 1.0f / std::sqrt (ratio);

    for (int bin = 0; bin < numBins; ++bin)
    {
        const auto source = (float) bin / ratio;

        float warped = 0.0f;

        if (source <= (float) (numBins - 1))
        {
            const auto lower = (int) source;
            const auto fraction = source - (float) lower;
            const auto upper = juce::jmin (numBins - 1, lower + 1);
            const auto* bins = magnitude.data();

            warped = bins[lower] + fraction * (bins[upper] - bins[lower]);
        }

        const auto real = data[2 * bin];
        const auto imaginary = data[2 * bin + 1];
        const auto current = std::sqrt (real * real + imaginary * imaginary);

        if (current > magnitudeFloor)
        {
            const auto scale = warped * levelCompensation / current;

            data[2 * bin]     = real * scale;
            data[2 * bin + 1] = imaginary * scale;
        }
        else
        {
            data[2 * bin]     = 0.0f;
            data[2 * bin + 1] = 0.0f;
        }
    }

    // The inverse transform expects the whole spectrum, so mirror the upper
    // half as the conjugate of the lower half.
    for (int bin = 1; bin < fftSize / 2; ++bin)
    {
        data[2 * (fftSize - bin)]     = data[2 * bin];
        data[2 * (fftSize - bin) + 1] = -data[2 * bin + 1];
    }

    fft->performRealOnlyInverseTransform (data);

    const auto scale = inverseTransformScale / overlapNormalisation;

    for (int i = 0; i < fftSize; ++i)
        state.overlap[(size_t) i] += data[i] * window[(size_t) i] * scale;

    // The oldest hop is now complete: every window that covers it has been
    // added, so it can be sent to the output.
    for (int i = 0; i < hopSize; ++i)
        pushOutput (channel, state.overlap[(size_t) i]);

    std::copy (state.overlap.begin() + hopSize, state.overlap.end(), state.overlap.begin());
    std::fill (state.overlap.end() - hopSize, state.overlap.end(), 0.0f);
}

//==============================================================================
void MyFirstFormantShifterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFormantShifterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFormantShifterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0 || ! framesPrepared || fft == nullptr)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedRatio.setTargetValue (std::pow (2.0f, shiftParameter->load() / 12.0f));
    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto channelsToProcess = juce::jmin (numChannels, maxChannels);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();
        frameRatio = smoothedRatio.getNextValue();

        for (int channel = 0; channel < channelsToProcess; ++channel)
        {
            auto& state = channels[(size_t) channel];
            const auto input = buffer.getSample (channel, sample);

            // Bypass and MIX both crossfade against this copy, so it has to
            // carry exactly the delay the STFT introduces.
            const auto dry = state.dry[(size_t) state.dryIndex];
            state.dry[(size_t) state.dryIndex] = input;
            state.dryIndex = (state.dryIndex + 1) % latencySamples;

            state.ring[(size_t) state.ringWrite] = input;
            state.ringWrite = (state.ringWrite + 1) % fftSize;

            if (++state.pending >= hopSize)
            {
                state.pending = 0;
                processFrame (channel, frameRatio);
            }

            const auto wet = popOutput (channel);
            buffer.setSample (channel, sample, dry * (1.0f - mix) + wet * mix);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFormantShifterAudioProcessor::createEditor()
{
    return new MyFirstFormantShifterAudioProcessorEditor (*this);
}

bool MyFirstFormantShifterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFormantShifterAudioProcessor::getName() const
{
    return "MyFirstFormantShifter";
}

bool MyFirstFormantShifterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFormantShifterAudioProcessor::producesMidi() const { return false; }
bool MyFirstFormantShifterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFormantShifterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstFormantShifterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFormantShifterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFormantShifterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFormantShifterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFormantShifterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFormantShifterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFormantShifterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFormantShifterAudioProcessor();
}
