#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to
    // be stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatDegrees (float degrees, int)
    {
        const auto rounded = std::round (degrees * 10.0f) / 10.0f;

        if (std::abs (rounded) < 0.05f)
            return "centre";

        return juce::String (rounded, 1) + " deg";
    }

    float parseDegrees (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.equalsIgnoreCase ("centre") || trimmed.equalsIgnoreCase ("center"))
            return 0.0f;

        return trimmed.retainCharacters ("-0123456789.").getFloatValue();
    }

    juce::String formatMetres (float metres, int)
    {
        const auto rounded = std::round (metres * 100.0f) / 100.0f;

        if (rounded < 0.005f)
            return "head";

        return juce::String (rounded, 2) + " m";
    }

    float parseMetres (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.equalsIgnoreCase ("head"))
            return 0.0f;

        return trimmed.retainCharacters ("-0123456789.").getFloatValue();
    }

    // Speed of sound in air at 20 degrees Celsius.
    constexpr double speedOfSound = 343.0;

    // The largest interaural time difference a human head produces, about
    // 0.65 ms when the source sits at the side.
    constexpr double maximumItdSeconds = 0.00065;

    constexpr float farEarFloor = 0.125f;   // -18 dB, so the far ear never vanishes

    constexpr float centreGain = 0.70710678f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBinauralPannerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::azimuth, versionHint }, "Azimuth",
        juce::NormalisableRange<float> { -90.0f, 90.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDegrees)
            .withValueFromStringFunction (parseDegrees)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::distance, versionHint }, "Distance",
        juce::NormalisableRange<float> { 0.0f, 20.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMetres)
            .withValueFromStringFunction (parseMetres)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::air, versionHint }, "Air",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstBinauralPannerAudioProcessor::MyFirstBinauralPannerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    azimuthParameter  = apvts.getRawParameterValue (ParamIDs::azimuth);
    distanceParameter = apvts.getRawParameterValue (ParamIDs::distance);
    airParameter      = apvts.getRawParameterValue (ParamIDs::air);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstBinauralPannerAudioProcessor::~MyFirstBinauralPannerAudioProcessor() = default;

//==============================================================================
void MyFirstBinauralPannerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    // Enough for the farthest distance plus the largest interaural delay.
    const auto longestDelay = (int) std::ceil ((20.0 / speedOfSound + maximumItdSeconds)
                                               * sampleRate) + 8;

    earDelayLine.prepare (2, longestDelay);
    earDelayLine.reset();

    lowpassState.fill (0.0f);

    constexpr double rampSeconds = 0.02;

    smoothedGainLeft.reset (sampleRate, rampSeconds);
    smoothedGainRight.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    // Start from the parameters rather than from zero, so the first block is
    // already at the right position instead of sliding into it.
    const auto azimuth = juce::degreesToRadians (azimuthParameter->load());
    const auto halfAngle = (azimuth + juce::MathConstants<float>::halfPi) * 0.5f;
    const auto distanceGain = 1.0f / (1.0f + distanceParameter->load());

    smoothedGainLeft.setCurrentAndTargetValue (
        juce::jmax (std::cos (halfAngle), farEarFloor) * distanceGain);
    smoothedGainRight.setCurrentAndTargetValue (
        juce::jmax (std::sin (halfAngle), farEarFloor) * distanceGain);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
}

void MyFirstBinauralPannerAudioProcessor::releaseResources()
{
}

bool MyFirstBinauralPannerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstBinauralPannerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstBinauralPannerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstBinauralPannerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto azimuth  = azimuthParameter->load();
    const auto distance = distanceParameter->load();
    const auto air      = airParameter->load() * 0.01f;

    const auto theta = juce::degreesToRadians (azimuth);
    const auto pan = std::sin (theta);

    // Equal-power pan law, with a floor on the far ear so a hard-panned source
    // still reaches the opposite ear the way a real head shadow does.
    const auto halfAngle = (theta + juce::MathConstants<float>::halfPi) * 0.5f;
    const auto distanceGain = 1.0f / (1.0f + distance);

    const auto gainLeft  = juce::jmax (std::cos (halfAngle), farEarFloor) * distanceGain;
    const auto gainRight = juce::jmax (std::sin (halfAngle), farEarFloor) * distanceGain;

    smoothedGainLeft.setTargetValue (gainLeft);
    smoothedGainRight.setTargetValue (gainRight);

    // A source on the right reaches the right ear first, so only the far ear
    // is delayed.
    const auto itdSeconds = maximumItdSeconds * (double) pan;
    const auto distanceDelay = distance / speedOfSound * sampleRate;

    leftDelaySamples  = (float) (distanceDelay + juce::jmax (0.0, itdSeconds) * sampleRate);
    rightDelaySamples = (float) (distanceDelay + juce::jmax (0.0, -itdSeconds) * sampleRate);

    // Air absorption: the ear that receives less direct sound is also darker.
    // `air` sets how strongly, and both cues are absent dead centre at the
    // listener, which keeps that position an exact, uncoloured pass.
    const auto dampingActive = air > 1.0e-4f && (std::abs (pan) > 1.0e-6f || distance > 1.0e-6f);
    const auto maxCutoff = (float) juce::jmin (20000.0, sampleRate * 0.45);
    const auto exponent = 0.5f + 2.5f * air;

    for (size_t ear = 0; ear < lowpassCoefficient.size(); ++ear)
    {
        const auto earGain = ear == 0 ? gainLeft : gainRight;

        if (! dampingActive)
        {
            lowpassCoefficient[ear] = 0.0f;
            continue;
        }

        const auto normalised = juce::jlimit (0.0f, 1.0f, earGain / centreGain);
        const auto cutoff = juce::jmax (400.0f, maxCutoff * std::pow (normalised, exponent));

        lowpassCoefficient[ear] = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                                    * cutoff / sampleRate);
    }

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);

    const auto stereo = numChannels >= 2;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto gainLeftNow  = smoothedGainLeft.getNextValue() * outputGain;
        const auto gainRightNow = smoothedGainRight.getNextValue() * outputGain;

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = stereo ? buffer.getSample (1, sample) : dryLeft;

        // A stereo source is collapsed to its mono centre before it is placed
        // on the head; two independent ears would need two panners.
        const auto input = stereo ? 0.5f * (dryLeft + dryRight) : dryLeft;

        earDelayLine.write (0, input);
        earDelayLine.write (1, input);

        // A delay below one sample would be clamped by the delay line, so read
        // the input directly in that case.
        auto leftPath  = leftDelaySamples  >= 1.0f ? earDelayLine.read (0, leftDelaySamples)  : input;
        auto rightPath = rightDelaySamples >= 1.0f ? earDelayLine.read (1, rightDelaySamples) : input;

        leftPath  = dampSample (0, leftPath);
        rightPath = dampSample (1, rightPath);

        earDelayLine.advance();

        const auto pannedLeft  = leftPath * gainLeftNow;
        const auto pannedRight = rightPath * gainRightNow;

        if (stereo)
        {
            buffer.setSample (0, sample, dryLeft  + wet * (pannedLeft  - dryLeft));
            buffer.setSample (1, sample, dryRight + wet * (pannedRight - dryRight));
        }
        else
        {
            // A mono bus has one speaker, so both ears are summed at equal
            // weight: that keeps the centre at the same level as stereo.
            const auto pannedMono = 0.5f * (pannedLeft + pannedRight);
            buffer.setSample (0, sample, dryLeft + wet * (pannedMono - dryLeft));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBinauralPannerAudioProcessor::createEditor()
{
    return new MyFirstBinauralPannerAudioProcessorEditor (*this);
}

bool MyFirstBinauralPannerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBinauralPannerAudioProcessor::getName() const
{
    return "MyFirstBinauralPanner";
}

bool MyFirstBinauralPannerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBinauralPannerAudioProcessor::producesMidi() const { return false; }
bool MyFirstBinauralPannerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstBinauralPannerAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstBinauralPannerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstBinauralPannerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstBinauralPannerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstBinauralPannerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstBinauralPannerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstBinauralPannerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBinauralPannerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBinauralPannerAudioProcessor();
}
