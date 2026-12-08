#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "WaivesDsp.h"

#include <algorithm>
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
    juce::String formatDecibels (float db, int)     { return juce::String (db, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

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

    // Below this a bin is treated as silent rather than -inf.
    constexpr float silenceFloorDb = -120.0f;

    // Per-bin gain smoothing: short enough to keep transients intact, long
    // enough to stop the gain chattering between frames (the source of the
    // "musical noise" an un-smoothed spectral gate produces).
    constexpr double gainSmoothingSeconds = 0.005;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralGateAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -90.0f, -10.0f, 0.1f }, -55.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::reduction, versionHint }, "Reduction",
        juce::NormalisableRange<float> { 0.0f, 60.0f, 0.1f }, 24.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 1000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralGateAudioProcessor::MyFirstSpectralGateAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    reductionParameter = apvts.getRawParameterValue (ParamIDs::reduction);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralGateAudioProcessor::~MyFirstSpectralGateAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralGateAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    fft = std::make_unique<juce::dsp::FFT> (fftOrder);

    fftData.assign ((size_t) (2 * fftSize), 0.0f);

    window.resize ((size_t) fftSize);

    double windowTotal = 0.0;
    double windowSquareTotal = 0.0;

    for (int i = 0; i < fftSize; ++i)
    {
        // Periodic Hann: with 75 % overlap the squared windows sum to a
        // constant, which is what makes the overlap-add output flat.
        const auto value = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                 * (double) i / (double) fftSize);
        window[(size_t) i] = (float) value;
        windowTotal += value;
        windowSquareTotal += value * value;
    }

    windowSum = (float) windowTotal;

    // Sum of the squared windows at this hop, so dividing by it restores unity.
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
        state.magnitude.assign ((size_t) numBins, 0.0f);
        state.gain.assign ((size_t) numBins, 1.0f);
        state.output.assign ((size_t) (4 * hopSize), 0.0f);
        state.dry.assign ((size_t) latencySamples, 0.0f);
    }

    resetFrames();

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // The dry path is delayed by the same amount as the overlap-add output, so
    // the two line up and the host's latency compensation stays correct.
    setLatencySamples (latencySamples);

    framesPrepared = true;
}

void MyFirstSpectralGateAudioProcessor::releaseResources()
{
    framesPrepared = false;
}

void MyFirstSpectralGateAudioProcessor::resetFrames() noexcept
{
    for (auto& state : channels)
    {
        std::fill (state.ring.begin(), state.ring.end(), 0.0f);
        std::fill (state.overlap.begin(), state.overlap.end(), 0.0f);
        std::fill (state.magnitude.begin(), state.magnitude.end(), 0.0f);
        std::fill (state.gain.begin(), state.gain.end(), 1.0f);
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

bool MyFirstSpectralGateAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpectralGateAudioProcessor::pushOutput (int channel, float value) noexcept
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

float MyFirstSpectralGateAudioProcessor::popOutput (int channel) noexcept
{
    auto& state = channels[(size_t) channel];

    if (state.outputCount <= 0)
        return 0.0f;

    const auto value = state.output[(size_t) state.outputRead];
    state.outputRead = (state.outputRead + 1) % (int) state.output.size();
    --state.outputCount;

    return value;
}

float MyFirstSpectralGateAudioProcessor::processFrame (int channel, float thresholdDb,
                                                       float reductionDb, float magnitudeRelease,
                                                       float gainSmoothing) noexcept
{
    auto& state = channels[(size_t) channel];
    auto* data = fftData.data();

    for (int i = 0; i < fftSize; ++i)
    {
        const auto index = (state.ringWrite + i) % fftSize;
        data[i] = state.ring[(size_t) index] * window[(size_t) i];
    }

    std::fill (data + fftSize, data + 2 * fftSize, 0.0f);

    fft->performRealOnlyForwardTransform (data);

    float deepestReductionDb = 0.0f;

    for (int bin = 0; bin <= fftSize / 2; ++bin)
    {
        const auto real = data[2 * bin];
        const auto imaginary = data[2 * bin + 1];
        const auto amplitude = 2.0f * std::sqrt (real * real + imaginary * imaginary) / windowSum;

        // Fast attack, slow release: a bin that just got loud opens at once,
        // while a bin that just went quiet fades out over the release time.
        auto& smoothed = state.magnitude[(size_t) bin];
        smoothed = std::max (amplitude, smoothed * magnitudeRelease);

        const auto levelDb = juce::Decibels::gainToDecibels (smoothed, silenceFloorDb);

        // Soft expansion below the threshold: full level at the threshold,
        // REDUCTION deep exactly at the floor. No hard switch, so no clicks.
        const auto targetDb = juce::jlimit (-reductionDb, 0.0f, levelDb - thresholdDb);
        const auto target = juce::Decibels::decibelsToGain (targetDb, silenceFloorDb);

        auto& gain = state.gain[(size_t) bin];
        gain += (1.0f - gainSmoothing) * (target - gain);

        if (! std::isfinite (gain))
            gain = target;

        deepestReductionDb = std::max (deepestReductionDb,
                                       -juce::Decibels::gainToDecibels (gain, silenceFloorDb));

        data[2 * bin]     = real * gain;
        data[2 * bin + 1] = imaginary * gain;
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

    return deepestReductionDb;
}

//==============================================================================
void MyFirstSpectralGateAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralGateAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralGateAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0 || ! framesPrepared || fft == nullptr)
        return;

    const auto thresholdDb = thresholdParameter->load();
    const auto reductionDb = juce::jmax (0.0f, reductionParameter->load());
    const auto releaseSec  = juce::jmax (0.001f, releaseParameter->load() * 0.001f);
    const auto bypassed    = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    // The per-bin state is updated once per hop, so the one-pole coefficients
    // are expressed in frames, not samples.
    const auto magnitudeRelease = (float) std::exp (-(double) hopSize / (releaseSec * sampleRate));
    const auto gainSmoothing = (float) std::exp (-(double) hopSize
                                                 / (gainSmoothingSeconds * sampleRate));

    const auto channelsToProcess = juce::jmin (numChannels, maxChannels);
    float peakReductionDb = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();

        for (int channel = 0; channel < channelsToProcess; ++channel)
        {
            auto& state = channels[(size_t) channel];
            const auto input = buffer.getSample (channel, sample);

            const auto dry = state.dry[(size_t) state.dryIndex];
            state.dry[(size_t) state.dryIndex] = input;
            state.dryIndex = (state.dryIndex + 1) % latencySamples;

            state.ring[(size_t) state.ringWrite] = input;
            state.ringWrite = (state.ringWrite + 1) % fftSize;

            if (++state.pending >= hopSize)
            {
                state.pending = 0;
                peakReductionDb = juce::jmax (peakReductionDb,
                                              processFrame (channel, thresholdDb, reductionDb,
                                                            magnitudeRelease, gainSmoothing));
            }

            const auto wet = popOutput (channel);
            buffer.setSample (channel, sample, dry * (1.0f - mix) + wet * mix);
        }
    }

    waives::dsp::updatePeak (reductionPeakDb, peakReductionDb);
}

float MyFirstSpectralGateAudioProcessor::getReductionDb() const noexcept
{
    return reductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralGateAudioProcessor::createEditor()
{
    return new MyFirstSpectralGateAudioProcessorEditor (*this);
}

bool MyFirstSpectralGateAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralGateAudioProcessor::getName() const
{
    return "MyFirstSpectralGate";
}

bool MyFirstSpectralGateAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralGateAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralGateAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralGateAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectralGateAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralGateAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralGateAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralGateAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralGateAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralGateAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralGateAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralGateAudioProcessor();
}
