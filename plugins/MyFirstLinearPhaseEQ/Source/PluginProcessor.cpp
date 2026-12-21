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

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatQ (float q, int)         { return juce::String (q, 2); }

    // H(z) = (b0 + b1 z^-1 + b2 z^-2) / (1 + a1 z^-1 + a2 z^-2) evaluated on the
    // unit circle. The trig terms are precomputed per bin, so retuning a band
    // never calls sin/cos inside the bin loop.
    float biquadMagnitude (const waives::dsp::Coefficients& c,
                           float cw, float sw, float c2w, float s2w) noexcept
    {
        const auto numRe = c[0] + c[1] * cw + c[2] * c2w;
        const auto numIm = -(c[1] * sw + c[2] * s2w);
        const auto denRe = 1.0f + c[3] * cw + c[4] * c2w;
        const auto denIm = -(c[3] * sw + c[4] * s2w);

        const auto numerator = std::sqrt (numRe * numRe + numIm * numIm);
        const auto denominator = std::sqrt (denRe * denRe + denIm * denIm);

        return denominator > 1.0e-9f ? numerator / denominator : 1.0f;
    }

    constexpr double pi = 3.14159265358979323846;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstLinearPhaseEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowGain, versionHint }, "Low Gain",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowFreq, versionHint }, "Low Freq",
        makeLogRange (20.0f, 1000.0f, 150.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bellGain, versionHint }, "Bell Gain",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bellFreq, versionHint }, "Bell Freq",
        makeLogRange (200.0f, 8000.0f, 1000.0f), 1000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bellQ, versionHint }, "Bell Q",
        makeLogRange (0.2f, 8.0f, 1.0f), 1.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highGain, versionHint }, "High Gain",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highFreq, versionHint }, "High Freq",
        makeLogRange (1000.0f, 20000.0f, 8000.0f), 8000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstLinearPhaseEQAudioProcessor::MyFirstLinearPhaseEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowGainParameter  = apvts.getRawParameterValue (ParamIDs::lowGain);
    lowFreqParameter  = apvts.getRawParameterValue (ParamIDs::lowFreq);
    bellGainParameter = apvts.getRawParameterValue (ParamIDs::bellGain);
    bellFreqParameter = apvts.getRawParameterValue (ParamIDs::bellFreq);
    bellQParameter    = apvts.getRawParameterValue (ParamIDs::bellQ);
    highGainParameter = apvts.getRawParameterValue (ParamIDs::highGain);
    highFreqParameter = apvts.getRawParameterValue (ParamIDs::highFreq);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);

    setLatencySamples (latencySamples());
}

MyFirstLinearPhaseEQAudioProcessor::~MyFirstLinearPhaseEQAudioProcessor() = default;

//==============================================================================
void MyFirstLinearPhaseEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    activeChannels = juce::jmax (1, getTotalNumOutputChannels());

    fftBuffer.assign ((size_t) fftSize * 2, 0.0f);
    window.resize ((size_t) fftSize);

    // sqrt-Hann on both sides: the squared window is a Hann, whose 50 %
    // overlap-add sums to exactly one.
    for (int i = 0; i < fftSize; ++i)
    {
        const auto hann = 0.5 - 0.5 * std::cos (2.0 * pi * (double) i / (double) fftSize);
        window[(size_t) i] = (float) std::sqrt (hann);
    }

    inputRing.assign ((size_t) activeChannels * (size_t) fftSize, 0.0f);
    overlap.assign ((size_t) activeChannels * (size_t) fftSize, 0.0f);
    outputRing.assign ((size_t) activeChannels * (size_t) fftSize * 2, 0.0f);

    binGain.assign ((size_t) fftSize / 2 + 1, 1.0f);

    const auto halfBins = (size_t) fftSize / 2 + 1;
    cosine.resize (halfBins);
    sine.resize (halfBins);
    cosine2.resize (halfBins);
    sine2.resize (halfBins);

    for (size_t bin = 0; bin < halfBins; ++bin)
    {
        const auto omega = 2.0 * pi * (double) bin / (double) fftSize;
        cosine[bin]  = (float) std::cos (omega);
        sine[bin]    = (float) std::sin (omega);
        cosine2[bin] = (float) std::cos (2.0 * omega);
        sine2[bin]   = (float) std::sin (2.0 * omega);
    }

    // Read before write, so a delay of fftSize samples needs fftSize + slack.
    dryDelay.prepare (activeChannels, fftSize + 8);

    inputWrite = 0;
    sinceFrame = 0;
    // The first frame starts one hop before the first sample, so priming the
    // write cursor one hop behind keeps the total latency at exactly fftSize.
    outputWrite = fftSize - hopSize;
    outputRead = 0;

    // 20 ms one-pole, measured in frames: the controls are only retuned when a
    // new hop is complete.
    const auto frameRate = sampleRate / (double) hopSize;
    const auto coefficient = 1.0 - std::exp (-1.0 / (0.02 * frameRate));

    smoothedLowGain.setCoefficient (coefficient);
    smoothedLowFreq.setCoefficient (coefficient);
    smoothedBellGain.setCoefficient (coefficient);
    smoothedBellFreq.setCoefficient (coefficient);
    smoothedBellQ.setCoefficient (coefficient);
    smoothedHighGain.setCoefficient (coefficient);
    smoothedHighFreq.setCoefficient (coefficient);
    smoothedOutputGain.setCoefficient (coefficient);

    smoothedLowGain.reset (lowGainParameter->load());
    smoothedLowFreq.reset (lowFreqParameter->load());
    smoothedBellGain.reset (bellGainParameter->load());
    smoothedBellFreq.reset (bellFreqParameter->load());
    smoothedBellQ.reset (bellQParameter->load());
    smoothedHighGain.reset (highGainParameter->load());
    smoothedHighFreq.reset (highFreqParameter->load());
    smoothedOutputGain.reset (juce::Decibels::decibelsToGain (outputParameter->load()));

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    updateBinGains (sampleRate);
}

void MyFirstLinearPhaseEQAudioProcessor::releaseResources()
{
}

bool MyFirstLinearPhaseEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
float MyFirstLinearPhaseEQAudioProcessor::responseDb (
    float frequency,
    float lowGainDb, float lowFrequency,
    float bellGainDb, float bellFrequency, float bellQ,
    float highGainDb, float highFrequency,
    double sampleRate) noexcept
{
    const auto rate = sampleRate > 0.0 ? sampleRate : 48000.0;

    const auto low  = waives::dsp::lowShelf (rate, lowFrequency, lowGainDb);
    const auto bell = waives::dsp::bell (rate, bellFrequency, bellGainDb, bellQ);
    const auto high = waives::dsp::highShelf (rate, highFrequency, highGainDb);

    const auto omega = 2.0 * pi * juce::jlimit (10.0, rate * 0.49, (double) frequency) / rate;

    const auto magnitude = biquadMagnitude (low, (float) std::cos (omega), (float) std::sin (omega),
                                            (float) std::cos (2.0 * omega), (float) std::sin (2.0 * omega))
                           * biquadMagnitude (bell, (float) std::cos (omega), (float) std::sin (omega),
                                              (float) std::cos (2.0 * omega), (float) std::sin (2.0 * omega))
                           * biquadMagnitude (high, (float) std::cos (omega), (float) std::sin (omega),
                                              (float) std::cos (2.0 * omega), (float) std::sin (2.0 * omega));

    return juce::Decibels::gainToDecibels (magnitude, -120.0f);
}

void MyFirstLinearPhaseEQAudioProcessor::updateBinGains (double sampleRate)
{
    const auto low  = waives::dsp::lowShelf (sampleRate, smoothedLowFreq.getCurrentValue(),
                                             smoothedLowGain.getCurrentValue());
    const auto bell = waives::dsp::bell (sampleRate, smoothedBellFreq.getCurrentValue(),
                                         smoothedBellGain.getCurrentValue(),
                                         smoothedBellQ.getCurrentValue());
    const auto high = waives::dsp::highShelf (sampleRate, smoothedHighFreq.getCurrentValue(),
                                              smoothedHighGain.getCurrentValue());

    const auto outputGain = smoothedOutputGain.getCurrentValue();
    const auto halfBins = fftSize / 2;

    for (int bin = 0; bin <= halfBins; ++bin)
    {
        const auto index = (size_t) bin;

        const auto magnitude = biquadMagnitude (low, cosine[index], sine[index],
                                                cosine2[index], sine2[index])
                               * biquadMagnitude (bell, cosine[index], sine[index],
                                                  cosine2[index], sine2[index])
                               * biquadMagnitude (high, cosine[index], sine[index],
                                                  cosine2[index], sine2[index]);

        binGain[index] = magnitude * outputGain;
    }
}

//==============================================================================
void MyFirstLinearPhaseEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstLinearPhaseEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstLinearPhaseEQAudioProcessor::renderFrame()
{
    const auto halfBins = fftSize / 2;
    const auto ringSize = (size_t) fftSize * 2;

    for (int channel = 0; channel < activeChannels; ++channel)
    {
        auto* ring = inputRing.data() + (size_t) channel * (size_t) fftSize;

        for (int i = 0; i < fftSize; ++i)
        {
            const auto index = (inputWrite + i) % fftSize;
            fftBuffer[(size_t) i] = ring[index] * window[(size_t) i];
        }

        fft.performRealOnlyForwardTransform (fftBuffer.data(), false);

        for (int bin = 0; bin <= halfBins; ++bin)
        {
            const auto gain = binGain[(size_t) bin];

            fftBuffer[(size_t) (2 * bin)]     *= gain;
            fftBuffer[(size_t) (2 * bin) + 1] *= gain;

            const auto mirror = fftSize - bin;

            if (bin > 0 && mirror < fftSize && mirror != bin)
            {
                fftBuffer[(size_t) (2 * mirror)]     *= gain;
                fftBuffer[(size_t) (2 * mirror) + 1] *= gain;
            }
        }

        fft.performRealOnlyInverseTransform (fftBuffer.data());

        auto* ola = overlap.data() + (size_t) channel * (size_t) fftSize;

        for (int i = 0; i < fftSize; ++i)
            ola[i] += fftBuffer[(size_t) i] * window[(size_t) i];

        auto* out = outputRing.data() + (size_t) channel * ringSize;

        // The first hop of the accumulator is complete: every later frame that
        // touches it has already been added.
        for (int i = 0; i < hopSize; ++i)
            out[(size_t) ((outputWrite + i) % (int) ringSize)] = ola[i];

        for (int i = 0; i < fftSize - hopSize; ++i)
            ola[i] = ola[i + hopSize];

        for (int i = fftSize - hopSize; i < fftSize; ++i)
            ola[i] = 0.0f;
    }

    outputWrite = (outputWrite + hopSize) % (int) ringSize;
}

void MyFirstLinearPhaseEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), activeChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedLowGain.setTarget (lowGainParameter->load());
    smoothedLowFreq.setTarget (lowFreqParameter->load());
    smoothedBellGain.setTarget (bellGainParameter->load());
    smoothedBellFreq.setTarget (bellFreqParameter->load());
    smoothedBellQ.setTarget (bellQParameter->load());
    smoothedHighGain.setTarget (highGainParameter->load());
    smoothedHighFreq.setTarget (highFreqParameter->load());
    smoothedOutputGain.setTarget (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto ringSize = (int) fftSize * 2;
    const auto delaySamples = (float) latencySamples();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        for (int channel = 0; channel < numChannels; ++channel)
            inputRing[(size_t) channel * (size_t) fftSize + (size_t) inputWrite]
                = buffer.getSample (channel, sample);

        inputWrite = (inputWrite + 1) % fftSize;

        if (++sinceFrame >= hopSize)
        {
            // Advance the smoothed controls once per frame (about 10 ms at
            // 48 kHz) and retune the bin gains from those values.
            smoothedLowGain.advance();
            smoothedLowFreq.advance();
            smoothedBellGain.advance();
            smoothedBellFreq.advance();
            smoothedBellQ.advance();
            smoothedHighGain.advance();
            smoothedHighFreq.advance();
            smoothedOutputGain.advance();

            updateBinGains (sampleRate);
            renderFrame();

            sinceFrame = 0;
        }

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto delayed = dryDelay.read (channel, delaySamples);

            dryDelay.write (channel, input);

            const auto* out = outputRing.data() + (size_t) channel * (size_t) ringSize;
            const auto processed = out[outputRead];

            buffer.setSample (channel, sample, delayed + wet * (processed - delayed));
        }

        dryDelay.advance();
        outputRead = (outputRead + 1) % ringSize;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstLinearPhaseEQAudioProcessor::createEditor()
{
    return new MyFirstLinearPhaseEQAudioProcessorEditor (*this);
}

bool MyFirstLinearPhaseEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstLinearPhaseEQAudioProcessor::getName() const
{
    return "MyFirstLinearPhaseEQ";
}

bool MyFirstLinearPhaseEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstLinearPhaseEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstLinearPhaseEQAudioProcessor::isMidiEffect() const { return false; }

double MyFirstLinearPhaseEQAudioProcessor::getTailLengthSeconds() const
{
    const auto rate = getSampleRate();
    return (double) latencySamples() / (rate > 0.0 ? rate : 48000.0);
}

//==============================================================================
int MyFirstLinearPhaseEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstLinearPhaseEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstLinearPhaseEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstLinearPhaseEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstLinearPhaseEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstLinearPhaseEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstLinearPhaseEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstLinearPhaseEQAudioProcessor();
}
