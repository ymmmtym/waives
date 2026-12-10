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
        return juce::roundToInt (hertz) >= 1000
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (juce::roundToInt (hertz)) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::roundToInt (milliseconds) >= 1000
                   ? juce::String (milliseconds / 1000.0f, 2) + " s"
                   : juce::String (juce::roundToInt (milliseconds)) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();

        // Check "ms" first: every millisecond string also ends in "s".
        if (trimmed.endsWithIgnoreCase ("ms"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("s"))
            return trimmed.dropLastCharacters (1).getFloatValue() * 1000.0f;

        return trimmed.getFloatValue();
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    float parsePercent (const juce::String& text)
    {
        return text.trim().trimCharactersAtEnd (" %").getFloatValue();
    }

    float parseDecibels (const juce::String& text)
    {
        return text.trim().trimCharactersAtEnd ("dB").getFloatValue();
    }

    // Log-spaced analysis bands. 20 bands over roughly seven octaves is the
    // classic speech-vocoder density; fewer sounds like a ring modulator, more
    // smears the consonants.
    constexpr double lowestBandHz  = 100.0;
    constexpr double highestBandHz = 8000.0;
    constexpr double bandQ         = 3.0;

    // The summed bands are uncorrelated, so their amplitudes add as
    // sqrt(numBands); this brings the wet signal back to roughly unity.
    // AppleClang rejects std::sqrt in a constant expression, so this is const.
    const float wetScale = 1.0f / (float) std::sqrt ((double) MyFirstVocoderAudioProcessor::numBands);

    // A carrier band with no energy must not produce an unbounded envelope
    // ratio. The carrier sample is tiny there, so the product still decays.
    constexpr float maximumEnvelopeRatio = 50.0f;

    enum CarrierMode { saw = 0, square = 1, noise = 2 };
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVocoderAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::carrier, versionHint }, "Carrier",
        juce::StringArray { "Saw", "Square", "Noise" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::pitch, versionHint }, "Carrier Pitch",
        makeLogRange (40.0f, 400.0f, 110.0f), 110.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 100.0f, 8.0f), 5.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (10.0f, 500.0f, 80.0f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstVocoderAudioProcessor::MyFirstVocoderAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    carrierParameter = apvts.getRawParameterValue (ParamIDs::carrier);
    pitchParameter   = apvts.getRawParameterValue (ParamIDs::pitch);
    attackParameter  = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstVocoderAudioProcessor::~MyFirstVocoderAudioProcessor() = default;

//==============================================================================
void MyFirstVocoderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto highFrequency = juce::jmin (highestBandHz, sampleRate * 0.45);
    const auto lowFrequency  = juce::jmin (lowestBandHz, highFrequency * 0.5);

    for (int band = 0; band < numBands; ++band)
    {
        const auto proportion = numBands > 1 ? (double) band / (double) (numBands - 1) : 0.0;
        const auto frequency = lowFrequency * std::pow (highFrequency / lowFrequency, proportion);

        bandCoefficients[(size_t) band] = waives::dsp::bandPass (sampleRate, frequency, bandQ);
    }

    for (int channel = 0; channel < maxChannels; ++channel)
    {
        noiseGenerators[(size_t) channel].seed (0x9e3779b9u + (std::uint32_t) channel * 0x85ebca6bu);

        for (size_t bandIndex = 0; bandIndex < bands[(size_t) channel].size(); ++bandIndex)
        {
            auto& band = bands[(size_t) channel][bandIndex];

            band.modulatorFilter.setCoefficients (bandCoefficients[bandIndex]);
            band.carrierFilter.setCoefficients (bandCoefficients[bandIndex]);
            band.modulatorFilter.reset();
            band.carrierFilter.reset();
            band.modulatorEnvelope = 0.0f;
            band.carrierEnvelope   = 0.0f;
        }
    }

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedPitch.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with bypass engaged starts dry, so the first block does
    // not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedPitch.setCurrentAndTargetValue (pitchParameter->load());

    oscillatorPhase = 0.0;
}

void MyFirstVocoderAudioProcessor::releaseResources()
{
}

bool MyFirstVocoderAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstVocoderAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstVocoderAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstVocoderAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                   bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedPitch.setTargetValue (pitchParameter->load());

    const auto attackCoefficient = (float) std::exp (
        -1.0 / juce::jmax (1.0, (double) attackParameter->load() * 0.001 * sampleRate));
    const auto releaseCoefficient = (float) std::exp (
        -1.0 / juce::jmax (1.0, (double) releaseParameter->load() * 0.001 * sampleRate));

    const auto carrierMode = juce::jlimit (0, 2,
                                           (int) std::lround (carrierParameter->load()));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet        = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto pitch      = smoothedPitch.getNextValue();

        const auto phaseIncrement = juce::jlimit (0.0, 0.45, (double) pitch / sampleRate);
        const auto sawSample    = (float) (2.0 * oscillatorPhase - 1.0);
        const auto squareSample = oscillatorPhase < 0.5 ? 1.0f : -1.0f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto carrierSample = carrierMode == noise
                                           ? noiseGenerators[(size_t) channel].next()
                                           : (carrierMode == square ? squareSample : sawSample);

            float wetSample = 0.0f;

            auto& channelBands = bands[(size_t) channel];

            for (size_t bandIndex = 0; bandIndex < channelBands.size(); ++bandIndex)
            {
                auto& band = channelBands[bandIndex];

                const auto modulator = band.modulatorFilter.processSample (dry);
                const auto carrier   = band.carrierFilter.processSample (carrierSample);

                const auto modulatorLevel = std::abs (modulator);
                const auto carrierLevel   = std::abs (carrier);

                const auto modulatorCoefficient = modulatorLevel > band.modulatorEnvelope
                                                      ? attackCoefficient
                                                      : releaseCoefficient;
                const auto carrierCoefficient = carrierLevel > band.carrierEnvelope
                                                    ? attackCoefficient
                                                    : releaseCoefficient;

                band.modulatorEnvelope = modulatorCoefficient * band.modulatorEnvelope
                                         + (1.0f - modulatorCoefficient) * modulatorLevel;
                band.carrierEnvelope = carrierCoefficient * band.carrierEnvelope
                                       + (1.0f - carrierCoefficient) * carrierLevel;

                // Transfer the modulator's band envelope onto the carrier band.
                // Below the threshold the ratio is exactly zero, so silence in
                // stays silence out instead of leaking the internal carrier.
                const auto envelopeRatio = band.modulatorEnvelope > 1.0e-6f
                                               ? juce::jlimit (0.0f, maximumEnvelopeRatio,
                                                               (band.modulatorEnvelope - 1.0e-6f)
                                                                   / (band.carrierEnvelope + 1.0e-6f))
                                               : 0.0f;

                wetSample += carrier * envelopeRatio;
            }

            wetSample *= wetScale;

            // Output trims the effect only: a settled bypass or a 0 % mix has
            // to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + wetSample * wet * outputGain);
        }

        oscillatorPhase += phaseIncrement;

        if (oscillatorPhase >= 1.0)
            oscillatorPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVocoderAudioProcessor::createEditor()
{
    return new MyFirstVocoderAudioProcessorEditor (*this);
}

bool MyFirstVocoderAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVocoderAudioProcessor::getName() const
{
    return "MyFirstVocoder";
}

bool MyFirstVocoderAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVocoderAudioProcessor::producesMidi() const { return false; }
bool MyFirstVocoderAudioProcessor::isMidiEffect() const { return false; }

double MyFirstVocoderAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstVocoderAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVocoderAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVocoderAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVocoderAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVocoderAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVocoderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVocoderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVocoderAudioProcessor();
}
