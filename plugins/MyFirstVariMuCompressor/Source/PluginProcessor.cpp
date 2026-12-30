#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int retuneInterval = 32;

    // The detector has no hang stage but must not ripple at twice the signal
    // frequency, so a short release turns the rectified input into a peak
    // reading instead of an average one.
    constexpr float detectorReleaseSeconds = 0.05f;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    float ratioForIndex (int index) noexcept
    {
        // A vari-mu never reaches the hard ratios of a FET; the value on the
        // menu is the slope above the knee.
        constexpr float ratios[] = { 1.5f, 2.0f, 3.0f, 4.0f };
        return ratios[(size_t) juce::jlimit (0, 3, index)];
    }

    /** Standard soft-knee gain reduction in dB. A zero knee falls back to a
        hard corner without dividing by zero. */
    float gainReductionForLevel (float levelDb, float thresholdDb, float ratio,
                                 float kneeDb) noexcept
    {
        const auto over = levelDb - thresholdDb;
        const auto slope = 1.0f - 1.0f / ratio;
        const auto halfKnee = 0.5f * kneeDb;

        if (kneeDb <= 0.0f)
            return over > 0.0f ? over * slope : 0.0f;

        if (over <= -halfKnee)
            return 0.0f;

        if (over >= halfKnee)
            return over * slope;

        const auto position = over + halfKnee;
        return slope * position * position / (2.0f * kneeDb);
    }

    // A fixed precision keeps the text stable across a round trip; a
    // magnitude-dependent one flips at the threshold.
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 2) + " ms";
    }

    float parseMilliseconds (const juce::String& text) { return text.getFloatValue(); }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 1) + " Hz"; }
    float parseHertz (const juce::String& text) { return text.getFloatValue(); }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVariMuCompressorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::ratio, versionHint }, "Ratio",
        juce::StringArray { "1.5 : 1", "2 : 1", "3 : 1", "4 : 1" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::attack, versionHint }, "Attack",
        makeLogRange (1.0f, 200.0f, 20.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (50.0f, 2000.0f, 400.0f), 400.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bias, versionHint }, "Bias",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::sidechain, versionHint }, "Sidechain",
        makeLogRange (20.0f, 500.0f, 100.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction ([] (const juce::String& text)
                                          { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstVariMuCompressorAudioProcessor::MyFirstVariMuCompressorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    ratioParameter     = apvts.getRawParameterValue (ParamIDs::ratio);
    kneeParameter      = apvts.getRawParameterValue (ParamIDs::knee);
    attackParameter    = apvts.getRawParameterValue (ParamIDs::attack);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    biasParameter      = apvts.getRawParameterValue (ParamIDs::bias);
    sidechainParameter = apvts.getRawParameterValue (ParamIDs::sidechain);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstVariMuCompressorAudioProcessor::~MyFirstVariMuCompressorAudioProcessor() = default;

//==============================================================================
void MyFirstVariMuCompressorAudioProcessor::updateCoefficients (double sampleRate,
                                                                float attackMs,
                                                                float releaseMs,
                                                                float sidechainHz) noexcept
{
    const auto attackSeconds = juce::jmax (0.0005, (double) attackMs * 0.001);
    const auto releaseSeconds = juce::jmax (0.01, (double) releaseMs * 0.001);

    attackCoefficient = (float) std::exp (-1.0 / (attackSeconds * sampleRate));
    // Two stages: the first lets go four times faster than the knob says, the
    // remaining tail uses the knob value. That is the "breathing" a vari-mu
    // does after a loud phrase.
    fastReleaseCoefficient = (float) std::exp (-1.0 / (0.25 * releaseSeconds * sampleRate));
    slowReleaseCoefficient = (float) std::exp (-1.0 / (releaseSeconds * sampleRate));
    peakReleaseCoefficient = slowReleaseCoefficient;

    const auto coefficients = waives::dsp::highPass (sampleRate, (double) sidechainHz, 0.707);

    for (auto& filter : detectorHighPass)
        filter.setCoefficients (coefficients);
}

void MyFirstVariMuCompressorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double smoothingSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);
    smoothedBias.reset (sampleRate, smoothingSeconds);
    smoothedAttackMs.reset (sampleRate, smoothingSeconds);
    smoothedReleaseMs.reset (sampleRate, smoothingSeconds);
    smoothedSidechainHz.reset (sampleRate, smoothingSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedMix.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
    smoothedBias.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, biasParameter->load() * 0.01f));
    smoothedAttackMs.setCurrentAndTargetValue (attackParameter->load());
    smoothedReleaseMs.setCurrentAndTargetValue (releaseParameter->load());
    smoothedSidechainHz.setCurrentAndTargetValue (sidechainParameter->load());

    for (auto& filter : detectorHighPass)
        filter.reset();

    detector = 0.0f;
    gainReductionDb = 0.0f;
    stagePeakDb = 0.0f;

    dcBlockX1.fill (0.0f);
    dcBlockY1.fill (0.0f);
    dcBlockCoefficient = (float) std::exp (-2.0 * 3.14159265358979323846 * 5.0 / sampleRate);

    gainReductionPeakDb.store (0.0f, std::memory_order_relaxed);
    currentGainReductionDb.store (0.0f, std::memory_order_relaxed);

    updateCoefficients (sampleRate, attackParameter->load(),
                        releaseParameter->load(), sidechainParameter->load());
}

void MyFirstVariMuCompressorAudioProcessor::releaseResources()
{
}

bool MyFirstVariMuCompressorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstVariMuCompressorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstVariMuCompressorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstVariMuCompressorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto threshold = thresholdParameter->load();
    const auto knee      = kneeParameter->load();
    const auto ratio     = ratioForIndex ((int) std::lround (ratioParameter->load()));

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);
    smoothedBias.setTargetValue (juce::jlimit (0.0f, 1.0f, biasParameter->load() * 0.01f));
    smoothedAttackMs.setTargetValue (attackParameter->load());
    smoothedReleaseMs.setTargetValue (releaseParameter->load());
    smoothedSidechainHz.setTargetValue (sidechainParameter->load());

    const auto detectorChannels = juce::jmin (2, numChannels);
    const auto peakRelease = (float) std::exp (-1.0 / ((double) detectorReleaseSeconds * sampleRate));
    auto blockPeakGainReduction = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto mix        = smoothedMix.getNextValue();
        const auto wet        = smoothedWet.getNextValue();
        const auto biasAmount = smoothedBias.getNextValue();
        const auto attackMs   = smoothedAttackMs.getNextValue();
        const auto releaseMs  = smoothedReleaseMs.getNextValue();
        const auto sidechainHz = smoothedSidechainHz.getNextValue();

        if (sample % retuneInterval == 0)
            updateCoefficients (sampleRate, attackMs, releaseMs, sidechainHz);

        auto rectified = 0.0f;

        for (int channel = 0; channel < detectorChannels; ++channel)
        {
            const auto sidechainSample = detectorHighPass[(size_t) channel]
                                             .processSample (buffer.getSample (channel, sample));
            rectified = juce::jmax (rectified, std::abs (sidechainSample));
        }

        detector = juce::jmax (rectified, detector * peakRelease);

        const auto levelDb = juce::Decibels::gainToDecibels (detector, -120.0f);
        const auto targetGainReduction = gainReductionForLevel (levelDb, threshold, ratio, knee);

        if (targetGainReduction > gainReductionDb)
        {
            gainReductionDb += (targetGainReduction - gainReductionDb) * attackCoefficient;
        }
        else
        {
            // While the reduction is still deep the fast stage drains most of
            // it; the slow stage owns the tail once it drops below a third of
            // this excursion's peak.
            const auto stageSwitchDb = juce::jmax (0.25f, 0.33f * stagePeakDb);
            const auto coefficient = gainReductionDb > stageSwitchDb
                                         ? fastReleaseCoefficient
                                         : slowReleaseCoefficient;
            gainReductionDb = targetGainReduction
                              + (gainReductionDb - targetGainReduction) * coefficient;

            if (gainReductionDb < 1.0e-4f)
                gainReductionDb = 0.0f;
        }

        stagePeakDb = juce::jmax (gainReductionDb, stagePeakDb * peakReleaseCoefficient);

        blockPeakGainReduction = juce::jmax (blockPeakGainReduction, gainReductionDb);

        const auto wetGain = juce::Decibels::decibelsToGain (-gainReductionDb);
        const auto blend = wet * mix;

        // Biased asymmetric stage: the DC the bias adds is subtracted again,
        // and the small-signal slope is normalised so the knob changes colour
        // rather than level.
        const auto tanhOffset = std::tanh (1.2f * biasAmount);
        const auto shapeGain = 1.0f + 2.0f * biasAmount;
        const auto shapeSlope = juce::jmax (1.0e-3f, shapeGain * (1.0f - tanhOffset * tanhOffset));

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            auto wetSample = dry * wetGain;

            if (biasAmount > 1.0e-4f)
            {
                const auto shaped = (std::tanh (shapeGain * wetSample + tanhOffset) - tanhOffset)
                                    / shapeSlope;
                wetSample += biasAmount * (shaped - wetSample);

                // A nonlinear stage driven off-centre produces DC; the blocker
                // keeps it out of the mix without touching the audio band.
                auto& x1 = dcBlockX1[(size_t) juce::jmin (channel, 1)];
                auto& y1 = dcBlockY1[(size_t) juce::jmin (channel, 1)];
                const auto blocked = wetSample - x1 + dcBlockCoefficient * y1;
                x1 = wetSample;
                y1 = blocked;
                wetSample = blocked;
            }

            wetSample *= outputGain;

            buffer.setSample (channel, sample, dry + blend * (wetSample - dry));
        }
    }

    currentGainReductionDb.store (gainReductionDb, std::memory_order_relaxed);

    if (blockPeakGainReduction > 0.0f)
    {
        auto previous = gainReductionPeakDb.load (std::memory_order_relaxed);

        while (previous < blockPeakGainReduction
               && ! gainReductionPeakDb.compare_exchange_weak (previous, blockPeakGainReduction,
                                                               std::memory_order_relaxed))
        {
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVariMuCompressorAudioProcessor::createEditor()
{
    return new MyFirstVariMuCompressorAudioProcessorEditor (*this);
}

bool MyFirstVariMuCompressorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVariMuCompressorAudioProcessor::getName() const
{
    return "MyFirstVariMuCompressor";
}

bool MyFirstVariMuCompressorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVariMuCompressorAudioProcessor::producesMidi() const { return false; }
bool MyFirstVariMuCompressorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstVariMuCompressorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstVariMuCompressorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVariMuCompressorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVariMuCompressorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVariMuCompressorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVariMuCompressorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVariMuCompressorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVariMuCompressorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVariMuCompressorAudioProcessor();
}
