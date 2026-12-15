#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "WaivesDsp.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // Hops per second at 48 kHz is about 187, so 30 ms is a handful of frames.
    constexpr double freezeRampSeconds = 0.03;

    // Below this a bin's held magnitude is treated as empty, which keeps the
    // blur gain division finite.
    constexpr float magnitudeFloor = 1.0e-9f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralFreezeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::freeze, versionHint }, "Freeze", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::blur, versionHint }, "Blur",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralFreezeAudioProcessor::MyFirstSpectralFreezeAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    freezeParameter = apvts.getRawParameterValue (ParamIDs::freeze);
    blurParameter   = apvts.getRawParameterValue (ParamIDs::blur);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralFreezeAudioProcessor::~MyFirstSpectralFreezeAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralFreezeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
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
        state.heldReal.assign ((size_t) numBins, 0.0f);
        state.heldImaginary.assign ((size_t) numBins, 0.0f);
        state.heldMagnitude.assign ((size_t) numBins, 0.0f);
        state.blurScratch.assign ((size_t) numBins, 0.0f);
        state.output.assign ((size_t) (4 * hopSize), 0.0f);
        state.dry.assign ((size_t) latencySamples, 0.0f);
    }

    resetFrames();

    // Start frozen if the session was saved that way, so the first block does
    // not leak a moment of dry audio before the ramp finishes.
    freezeAmount = freezeParameter->load() > 0.5f ? 1.0f : 0.0f;
    freezeAmountPublished.store (freezeAmount, std::memory_order_relaxed);

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // The dry path is delayed by the same amount as the overlap-add output, so
    // the two line up and the host's latency compensation stays correct.
    setLatencySamples (latencySamples);

    framesPrepared = true;
}

void MyFirstSpectralFreezeAudioProcessor::releaseResources()
{
    framesPrepared = false;
}

void MyFirstSpectralFreezeAudioProcessor::resetFrames() noexcept
{
    for (auto& state : channels)
    {
        std::fill (state.ring.begin(), state.ring.end(), 0.0f);
        std::fill (state.overlap.begin(), state.overlap.end(), 0.0f);
        std::fill (state.heldReal.begin(), state.heldReal.end(), 0.0f);
        std::fill (state.heldImaginary.begin(), state.heldImaginary.end(), 0.0f);
        std::fill (state.heldMagnitude.begin(), state.heldMagnitude.end(), 0.0f);
        std::fill (state.blurScratch.begin(), state.blurScratch.end(), 0.0f);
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

bool MyFirstSpectralFreezeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpectralFreezeAudioProcessor::pushOutput (int channel, float value) noexcept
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

float MyFirstSpectralFreezeAudioProcessor::popOutput (int channel) noexcept
{
    auto& state = channels[(size_t) channel];

    if (state.outputCount <= 0)
        return 0.0f;

    const auto value = state.output[(size_t) state.outputRead];
    state.outputRead = (state.outputRead + 1) % (int) state.output.size();
    --state.outputCount;

    return value;
}

void MyFirstSpectralFreezeAudioProcessor::processFrame (int channel, float targetFreeze,
                                                       float blurAmount,
                                                       float freezeSmoothing) noexcept
{
    auto& state = channels[(size_t) channel];
    auto* data = fftData.data();

    if (channel == 0)
    {
        freezeAmount += freezeSmoothing * (targetFreeze - freezeAmount);
        freezeAmountPublished.store (freezeAmount, std::memory_order_relaxed);
    }

    for (int i = 0; i < fftSize; ++i)
    {
        const auto index = (state.ringWrite + i) % fftSize;
        data[i] = state.ring[(size_t) index] * window[(size_t) i];
    }

    std::fill (data + fftSize, data + 2 * fftSize, 0.0f);

    fft->performRealOnlyForwardTransform (data);

    // Below this the freeze is off enough that the live spectrum is still what
    // should be held. Keeping the capture current means engaging FREEZE always
    // holds the audio that was playing at that moment.
    const auto holding = freezeAmount > 1.0e-4f;

    if (! holding)
    {
        // Keep the capture current, so engaging FREEZE holds whatever was
        // playing at that moment.
        for (int bin = 0; bin <= fftSize / 2; ++bin)
        {
            const auto real = data[2 * bin];
            const auto imaginary = data[2 * bin + 1];

            state.heldReal[(size_t) bin] = real;
            state.heldImaginary[(size_t) bin] = imaginary;
            state.heldMagnitude[(size_t) bin] = std::sqrt (real * real + imaginary * imaginary);
        }
    }
    else
    {
        // BLUR smooths the held magnitudes across neighbouring bins; scaling
        // the result back to the held total keeps the level stable while the
        // tone softens.
        float heldTotal = 0.0f;
        float blurredTotal = 0.0f;

        for (int bin = 0; bin <= fftSize / 2; ++bin)
        {
            const auto previous = state.heldMagnitude[(size_t) juce::jmax (0, bin - 1)];
            const auto next = state.heldMagnitude[(size_t) juce::jmin (fftSize / 2, bin + 1)];
            const auto smoothed = 0.25f * previous
                                  + 0.5f * state.heldMagnitude[(size_t) bin]
                                  + 0.25f * next;

            state.blurScratch[(size_t) bin] = state.heldMagnitude[(size_t) bin]
                                              + blurAmount * (smoothed - state.heldMagnitude[(size_t) bin]);

            heldTotal += state.heldMagnitude[(size_t) bin];
            blurredTotal += state.blurScratch[(size_t) bin];
        }

        const auto levelScale = (heldTotal > magnitudeFloor && blurredTotal > magnitudeFloor)
                                    ? heldTotal / blurredTotal
                                    : 1.0f;

        for (int bin = 0; bin <= fftSize / 2; ++bin)
        {
            const auto real = data[2 * bin];
            const auto imaginary = data[2 * bin + 1];

            const auto gain = (state.blurScratch[(size_t) bin] * levelScale)
                              / juce::jmax (magnitudeFloor, state.heldMagnitude[(size_t) bin]);

            const auto frozenReal = state.heldReal[(size_t) bin] * gain;
            const auto frozenImaginary = state.heldImaginary[(size_t) bin] * gain;

            data[2 * bin]     = real + freezeAmount * (frozenReal - real);
            data[2 * bin + 1] = imaginary + freezeAmount * (frozenImaginary - imaginary);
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
void MyFirstSpectralFreezeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralFreezeAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralFreezeAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0 || ! framesPrepared || fft == nullptr)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto targetFreeze = bypassed ? 0.0f : (freezeParameter->load() > 0.5f ? 1.0f : 0.0f);
    const auto blurAmount = juce::jlimit (0.0f, 1.0f, blurParameter->load() * 0.01f);

    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto freezeSmoothing = (float) (1.0 - std::exp (-(double) hopSize
                                                          / (freezeRampSeconds * sampleRate)));

    const auto channelsToProcess = juce::jmin (numChannels, maxChannels);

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
                processFrame (channel, targetFreeze, blurAmount, freezeSmoothing);
            }

            const auto wet = popOutput (channel);
            buffer.setSample (channel, sample, dry * (1.0f - mix) + wet * mix);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralFreezeAudioProcessor::createEditor()
{
    return new MyFirstSpectralFreezeAudioProcessorEditor (*this);
}

bool MyFirstSpectralFreezeAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralFreezeAudioProcessor::getName() const
{
    return "MyFirstSpectralFreeze";
}

bool MyFirstSpectralFreezeAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralFreezeAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralFreezeAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralFreezeAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSpectralFreezeAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralFreezeAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralFreezeAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralFreezeAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralFreezeAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralFreezeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralFreezeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralFreezeAudioProcessor();
}
