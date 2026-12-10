#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <cstdlib>

namespace
{
    constexpr double maxDelayMs = 20.0;
    constexpr double smoothingSeconds = 0.02;

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 2) + " ms";
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstStereoAlignerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::delay, versionHint }, "Delay",
        juce::NormalisableRange<float> { 0.0f, (float) maxDelayMs, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::channel, versionHint }, "Delay channel",
        juce::StringArray { "Right", "Left" }, 0));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::polarity, versionHint }, "Polarity",
        juce::StringArray { "Normal", "Invert right", "Invert left", "Invert both" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstStereoAlignerAudioProcessor::MyFirstStereoAlignerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    delayParameter    = apvts.getRawParameterValue (ParamIDs::delay);
    channelParameter  = apvts.getRawParameterValue (ParamIDs::channel);
    polarityParameter = apvts.getRawParameterValue (ParamIDs::polarity);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstStereoAlignerAudioProcessor::~MyFirstStereoAlignerAudioProcessor() = default;

//==============================================================================
void MyFirstStereoAlignerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    currentChannels.store (getTotalNumInputChannels(), std::memory_order_relaxed);

    // Both channels always run through the full 20 ms lookahead, and the extra
    // delay is added on top of it. That keeps the reported latency constant, so
    // bypass can crossfade to a time-aligned dry signal.
    const auto latency = (int) std::lround (sampleRate * maxDelayMs * 0.001);
    fixedLatency.store (latency, std::memory_order_relaxed);
    setLatencySamples (latency);

    delayLine.prepare (2, latency * 2 + 8);
    delayLine.reset();

    captureFifo.reset();
    captureLeft.assign ((size_t) captureFrames, 0.0f);
    captureRight.assign ((size_t) captureFrames, 0.0f);

    correlationMeter.prepare (sampleRate);
    correlation.store (0.0f, std::memory_order_relaxed);

    smoothedExtraDelay.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    const auto extra = juce::jlimit (0.0f, (float) latency,
                                     delayParameter->load() * 0.001f * (float) sampleRate);

    smoothedExtraDelay.setCurrentAndTargetValue (extra);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstStereoAlignerAudioProcessor::releaseResources()
{
}

bool MyFirstStereoAlignerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstStereoAlignerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstStereoAlignerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstStereoAlignerAudioProcessor::captureInput (const juce::AudioBuffer<float>& buffer) noexcept
{
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    captureFifo.prepareToWrite (buffer.getNumSamples(), start1, size1, start2, size2);

    const auto* left = buffer.getReadPointer (0);
    const auto* right = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : left;

    for (int i = 0; i < size1; ++i)
    {
        captureLeft[(size_t) (start1 + i)] = left[i];
        captureRight[(size_t) (start1 + i)] = right[i];
    }

    for (int i = 0; i < size2; ++i)
    {
        captureLeft[(size_t) (start2 + i)] = left[size1 + i];
        captureRight[(size_t) (start2 + i)] = right[size1 + i];
    }

    captureFifo.finishedWrite (size1 + size2);
}

void MyFirstStereoAlignerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    captureInput (buffer);

    const auto channelIndex  = juce::jlimit (0, 1, (int) std::lround (channelParameter->load()));
    const auto polarityIndex = juce::jlimit (0, 3, (int) std::lround (polarityParameter->load()));

    const auto invertLeft  = polarityIndex == 2 || polarityIndex == 3;
    const auto invertRight = polarityIndex == 1 || polarityIndex == 3;

    const auto base = (float) fixedLatency.load (std::memory_order_relaxed);
    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    const auto extraTarget = juce::jlimit (0.0f, base,
                                           delayParameter->load() * 0.001f * (float) sampleRate);

    smoothedExtraDelay.setTargetValue (extraTarget);
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto stereo = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto extra = smoothedExtraDelay.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        const auto inLeft  = buffer.getSample (0, sample);
        const auto inRight = stereo ? buffer.getSample (1, sample) : inLeft;

        delayLine.write (0, inLeft);
        delayLine.write (1, inRight);

        const auto leftDelay  = base + (stereo && channelIndex == 1 ? extra : 0.0f);
        const auto rightDelay = base + (stereo && channelIndex == 0 ? extra : 0.0f);

        auto outLeft  = delayLine.read (0, leftDelay);
        auto outRight = delayLine.read (1, rightDelay);

        // The bypass target is the same delay without the polarity change, so
        // the crossfade never mixes two different points in time.
        const auto dryLeft  = delayLine.read (0, base);
        const auto dryRight = delayLine.read (1, base);

        if (invertLeft)
            outLeft = -outLeft;

        if (invertRight)
            outRight = -outRight;

        correlationMeter.push (outLeft, outRight);

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (stereo)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);

        delayLine.advance();
    }

    correlation.store (correlationMeter.get(), std::memory_order_relaxed);
}

//==============================================================================
bool MyFirstStereoAlignerAudioProcessor::performAutoAlign()
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
    {
        lastAlignStatus = "Not prepared";
        return false;
    }

    if (currentChannels.load (std::memory_order_relaxed) < 2)
    {
        lastAlignStatus = "Mono input";
        return false;
    }

    const auto ready = captureFifo.getNumReady();

    if (ready < minAnalysisFrames)
    {
        lastAlignStatus = "Not enough audio";
        return false;
    }

    std::vector<float> left ((size_t) ready), right ((size_t) ready);

    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    captureFifo.prepareToRead (ready, start1, size1, start2, size2);

    std::copy_n (captureLeft.begin() + start1, size1, left.begin());
    std::copy_n (captureRight.begin() + start1, size1, right.begin());
    std::copy_n (captureLeft.begin() + start2, size2, left.begin() + size1);
    std::copy_n (captureRight.begin() + start2, size2, right.begin() + size1);

    captureFifo.finishedRead (ready);

    const auto window = juce::jmin (ready, analysisFrames);
    const auto offset = ready - window;
    const auto maxLag = (int) std::lround (sampleRate * maxDelayMs * 0.001);

    const auto result = waives::stereoaligner::findBestLag (left.data() + offset,
                                                            right.data() + offset,
                                                            window, maxLag);

    if (! result.valid)
    {
        lastAlignStatus = "No clear correlation";
        return false;
    }

    const auto lag = juce::jlimit (-maxLag, maxLag, result.lagSamples);
    const auto delayMs = juce::jlimit (0.0f, (float) maxDelayMs,
                                       (float) std::abs (lag) * 1000.0f / (float) sampleRate);

    setParameterValue (ParamIDs::delay, delayMs);

    if (lag > 0)
        setParameterValue (ParamIDs::channel, 1.0f);
    else if (lag < 0)
        setParameterValue (ParamIDs::channel, 0.0f);

    lastAlignStatus = lag == 0
                          ? juce::String ("Aligned: 0 samples")
                          : "Aligned: " + juce::String (std::abs (lag)) + " samples ("
                                + juce::String (delayMs, 2) + " ms) on the "
                                + (lag > 0 ? "left" : "right");

    return true;
}

juce::String MyFirstStereoAlignerAudioProcessor::getLastAlignStatus() const
{
    return lastAlignStatus;
}

void MyFirstStereoAlignerAudioProcessor::setParameterValue (const char* parameterID, float realValue)
{
    if (auto* parameter = apvts.getParameter (parameterID))
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstStereoAlignerAudioProcessor::createEditor()
{
    return new MyFirstStereoAlignerAudioProcessorEditor (*this);
}

bool MyFirstStereoAlignerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstStereoAlignerAudioProcessor::getName() const
{
    return "MyFirstStereoAligner";
}

bool MyFirstStereoAlignerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstStereoAlignerAudioProcessor::producesMidi() const { return false; }
bool MyFirstStereoAlignerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstStereoAlignerAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstStereoAlignerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstStereoAlignerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstStereoAlignerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstStereoAlignerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstStereoAlignerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstStereoAlignerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstStereoAlignerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstStereoAlignerAudioProcessor();
}
