#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, milliseconds < 10.0f ? 2 : 1) + " ms";
    }

    // A whole hop is the shortest delay the ring can express: reading frame
    // `historyWrite` itself would need this frame's own bins before they exist.
    constexpr float minFramesDelay = 1.0f;

    // TONE tilts the delayed spectrum by this much at either end, in decibels.
    constexpr float tiltRangeDecibels = 6.0f;

    constexpr float maxFeedback = 0.85f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpectralDelayAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::delay, versionHint }, "Delay",
        juce::NormalisableRange<float> { 1.0f, 400.0f, 0.01f, 0.35f }, 150.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::spread, versionHint }, "Spread",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::feedback, versionHint }, "Feedback",
        juce::NormalisableRange<float> { 0.0f, 85.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpectralDelayAudioProcessor::MyFirstSpectralDelayAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    delayParameter    = apvts.getRawParameterValue (ParamIDs::delay);
    spreadParameter   = apvts.getRawParameterValue (ParamIDs::spread);
    feedbackParameter = apvts.getRawParameterValue (ParamIDs::feedback);
    toneParameter     = apvts.getRawParameterValue (ParamIDs::tone);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpectralDelayAudioProcessor::~MyFirstSpectralDelayAudioProcessor() = default;

//==============================================================================
void MyFirstSpectralDelayAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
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

    overlapNormalisation = (float) (windowSquareTotal / (double) hopSize);

    // The real-only inverse transform may or may not divide by fftSize, so
    // measure the round-trip gain instead of assuming it.
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    fftData[0] = 1.0f;
    fft->performRealOnlyForwardTransform (fftData.data());
    fft->performRealOnlyInverseTransform (fftData.data());

    const auto roundTripGain = fftData[0];
    inverseTransformScale = roundTripGain > 0.0f ? 1.0f / roundTripGain : 1.0f;

    tiltGains.assign ((size_t) numBins, 1.0f);

    hopRotationReal.assign ((size_t) numBins, 1.0f);
    hopRotationImaginary.assign ((size_t) numBins, 0.0f);

    for (int bin = 0; bin < numBins; ++bin)
    {
        const auto angle = 2.0 * juce::MathConstants<double>::pi * (double) bin
                           * (double) hopSize / (double) fftSize;
        hopRotationReal[(size_t) bin] = (float) std::cos (angle);
        hopRotationImaginary[(size_t) bin] = (float) std::sin (angle);
    }

    for (auto& state : channels)
    {
        state.ring.assign ((size_t) fftSize, 0.0f);
        state.overlap.assign ((size_t) fftSize, 0.0f);
        state.historyReal.assign ((size_t) (maxHistoryFrames * numBins), 0.0f);
        state.historyImaginary.assign ((size_t) (maxHistoryFrames * numBins), 0.0f);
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

void MyFirstSpectralDelayAudioProcessor::releaseResources()
{
    framesPrepared = false;
}

void MyFirstSpectralDelayAudioProcessor::resetFrames() noexcept
{
    for (auto& state : channels)
    {
        std::fill (state.ring.begin(), state.ring.end(), 0.0f);
        std::fill (state.overlap.begin(), state.overlap.end(), 0.0f);
        std::fill (state.historyReal.begin(), state.historyReal.end(), 0.0f);
        std::fill (state.historyImaginary.begin(), state.historyImaginary.end(), 0.0f);
        std::fill (state.output.begin(), state.output.end(), 0.0f);
        std::fill (state.dry.begin(), state.dry.end(), 0.0f);

        state.ringWrite = 0;
        state.pending = 0;
        state.historyWrite = 0;
        state.outputRead = 0;
        state.outputWrite = 0;
        state.outputCount = 0;
        state.dryIndex = 0;
    }
}

bool MyFirstSpectralDelayAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpectralDelayAudioProcessor::pushOutput (int channel, float value) noexcept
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

float MyFirstSpectralDelayAudioProcessor::popOutput (int channel) noexcept
{
    auto& state = channels[(size_t) channel];

    if (state.outputCount <= 0)
        return 0.0f;

    const auto value = state.output[(size_t) state.outputRead];
    state.outputRead = (state.outputRead + 1) % (int) state.output.size();
    --state.outputCount;

    return value;
}

void MyFirstSpectralDelayAudioProcessor::updateTiltGains (float tone) noexcept
{
    const auto tiltDecibels = juce::jlimit (-1.0f, 1.0f, tone) * tiltRangeDecibels;

    for (int bin = 0; bin < numBins; ++bin)
    {
        const auto position = (float) bin / (float) (numBins - 1);
        const auto decibels = tiltDecibels * (2.0f * position - 1.0f);
        tiltGains[(size_t) bin] = juce::Decibels::decibelsToGain (decibels);
    }
}

void MyFirstSpectralDelayAudioProcessor::processFrame (int channel, float delaySamples,
                                                       float spread, float feedback) noexcept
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

    const auto frameDelayLimit = (float) (maxHistoryFrames - 2);

    for (int bin = 0; bin < numBins; ++bin)
    {
        // SPREAD tilts the delay times across the spectrum: +100 % delays the
        // high bins twice as long as the base time and the low bins not at all,
        // -100 % does the opposite.
        const auto position = (float) bin / (float) (numBins - 1);
        const auto factor = juce::jlimit (0.1f, 2.0f, 1.0f + spread * (2.0f * position - 1.0f));
        const auto framesDelay = juce::jlimit (minFramesDelay, frameDelayLimit,
                                               delaySamples * factor / (float) hopSize);

        const auto wholeFrames = (int) std::floor (framesDelay);
        const auto fraction = framesDelay - (float) wholeFrames;

        // Frame slots are written oldest to newest, so the slot that is
        // `wholeFrames` behind the write head is the newer of the two
        // neighbours used by the fractional read.
        const auto newer = (state.historyWrite - wholeFrames + maxHistoryFrames) % maxHistoryFrames;
        const auto older = (newer - 1 + maxHistoryFrames) % maxHistoryFrames;

        const auto newerIndex = (size_t) (newer * numBins + bin);
        const auto olderIndex = (size_t) (older * numBins + bin);

        const auto newerReal = state.historyReal[newerIndex];
        const auto newerImaginary = state.historyImaginary[newerIndex];
        const auto olderReal = state.historyReal[olderIndex];
        const auto olderImaginary = state.historyImaginary[olderIndex];

        // The older frame is one hop behind, so its bins have turned by one hop
        // of phase. Rotate it forward before blending: interpolating the raw
        // complex values would cancel a steady tone instead of delaying it.
        const auto rotateReal = hopRotationReal[(size_t) bin];
        const auto rotateImaginary = hopRotationImaginary[(size_t) bin];

        const auto olderAlignedReal = olderReal * rotateReal - olderImaginary * rotateImaginary;
        const auto olderAlignedImaginary = olderReal * rotateImaginary + olderImaginary * rotateReal;

        const auto wetReal = newerReal + fraction * (olderAlignedReal - newerReal);
        const auto wetImaginary = newerImaginary
                                  + fraction * (olderAlignedImaginary - newerImaginary);

        const auto inputReal = data[2 * bin];
        const auto inputImaginary = data[2 * bin + 1];

        // The feedback loop stores the delayed spectrum plus the live input, so
        // each pass through the ring decays by `feedback`. TONE is applied on
        // the way out only: tilting inside the loop would make the high bins
        // gain more than 1 with a positive tilt and run away.
        const auto slot = (size_t) (state.historyWrite * numBins + bin);
        state.historyReal[slot] = inputReal + feedback * wetReal;
        state.historyImaginary[slot] = inputImaginary + feedback * wetImaginary;

        data[2 * bin]     = wetReal * tiltGains[(size_t) bin];
        data[2 * bin + 1] = wetImaginary * tiltGains[(size_t) bin];
    }

    state.historyWrite = (state.historyWrite + 1) % maxHistoryFrames;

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
void MyFirstSpectralDelayAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpectralDelayAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpectralDelayAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    smoothedMix.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto delaySamples = juce::jlimit (0.0f, 400.0f, delayParameter->load())
                              * 0.001f * (float) sampleRate;
    const auto spread = juce::jlimit (-1.0f, 1.0f, spreadParameter->load() * 0.01f);
    const auto feedback = juce::jlimit (0.0f, maxFeedback, feedbackParameter->load() * 0.01f);

    updateTiltGains (toneParameter->load() * 0.01f);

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
                processFrame (channel, delaySamples, spread, feedback);
            }

            const auto wet = popOutput (channel);
            buffer.setSample (channel, sample, dry * (1.0f - mix) + wet * mix);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpectralDelayAudioProcessor::createEditor()
{
    return new MyFirstSpectralDelayAudioProcessorEditor (*this);
}

bool MyFirstSpectralDelayAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpectralDelayAudioProcessor::getName() const
{
    return "MyFirstSpectralDelay";
}

bool MyFirstSpectralDelayAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpectralDelayAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpectralDelayAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpectralDelayAudioProcessor::getTailLengthSeconds() const { return 4.0; }

//==============================================================================
int MyFirstSpectralDelayAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpectralDelayAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpectralDelayAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpectralDelayAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpectralDelayAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpectralDelayAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpectralDelayAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpectralDelayAudioProcessor();
}
