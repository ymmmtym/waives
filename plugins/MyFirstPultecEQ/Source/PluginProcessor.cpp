#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Pultec-style corners. The low boost and the low attenuation share a
    // frequency on purpose: the boost is steep and the attenuation is gentle,
    // so together they leave a bump below the corner and a dip just above it.
    constexpr std::array<float, 5> lowFrequencies { 20.0f, 30.0f, 60.0f, 100.0f, 150.0f };
    constexpr std::array<float, 6> highBoostFrequencies { 3000.0f, 5000.0f, 8000.0f,
                                                          10000.0f, 12000.0f, 16000.0f };
    constexpr std::array<float, 3> highCutFrequencies { 5000.0f, 10000.0f, 20000.0f };

    constexpr const char* lowFrequencyNames[] { "20 Hz", "30 Hz", "60 Hz", "100 Hz", "150 Hz" };
    constexpr const char* highBoostFrequencyNames[] { "3 kHz", "5 kHz", "8 kHz", "10 kHz",
                                                      "12 kHz", "16 kHz" };
    constexpr const char* highCutFrequencyNames[] { "5 kHz", "10 kHz", "20 kHz" };

    constexpr double lowBoostSlope = 1.0;
    constexpr double lowCutSlope   = 0.4;
    constexpr double highCutSlope  = 0.9;

    // Recomputing the shelves every 32 samples keeps a knob move smooth without
    // doing eight trig-heavy coefficient sets per sample.
    constexpr int coefficientInterval = 32;

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    // 0 = widest high boost, 10 = narrowest.
    double bandwidthToSlope (float bandwidth) noexcept
    {
        return 0.35 + 0.065 * (double) juce::jlimit (0.0f, 10.0f, bandwidth);
    }

    struct BandCoefficients
    {
        waives::dsp::Coefficients coefficients = waives::dsp::identity();
        bool flat = true;
    };

    // The RBJ shelves are only identity up to rounding, and FMA makes that
    // rounding audible to a bit-exact test, so 0 dB becomes the exact identity.
    BandCoefficients makeShelf (double sampleRate, double frequency, float gainDb,
                                double slope, bool high) noexcept
    {
        BandCoefficients band;
        band.flat = std::abs (gainDb) < 1.0e-4f;

        if (band.flat)
            return band;

        band.coefficients = high ? waives::dsp::highShelf (sampleRate, frequency, (double) gainDb, slope)
                                 : waives::dsp::lowShelf (sampleRate, frequency, (double) gainDb, slope);
        return band;
    }

    double magnitudeDb (const waives::dsp::Coefficients& c, double frequency,
                        double sampleRate) noexcept
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto cosOne = std::cos (omega);
        const auto sinOne = std::sin (omega);
        const auto cosTwo = std::cos (2.0 * omega);
        const auto sinTwo = std::sin (2.0 * omega);

        const auto numeratorRe   = (double) c[0] + (double) c[1] * cosOne + (double) c[2] * cosTwo;
        const auto numeratorIm   = -((double) c[1] * sinOne + (double) c[2] * sinTwo);
        const auto denominatorRe = 1.0 + (double) c[3] * cosOne + (double) c[4] * cosTwo;
        const auto denominatorIm = -((double) c[3] * sinOne + (double) c[4] * sinTwo);

        const auto numerator   = std::sqrt (numeratorRe * numeratorRe + numeratorIm * numeratorIm);
        const auto denominator = std::sqrt (denominatorRe * denominatorRe
                                            + denominatorIm * denominatorIm);

        return denominator > 0.0 ? 20.0 * std::log10 (numerator / denominator) : 0.0;
    }

    int choiceIndex (float value, int count) noexcept
    {
        return juce::jlimit (0, count - 1, (int) std::lround (value));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPultecEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    const auto gainRange = juce::NormalisableRange<float> { 0.0f, 15.0f, 0.01f };

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::lowBoostFrequency, versionHint }, "Low Boost Freq",
        juce::StringArray (lowFrequencyNames, (int) lowFrequencies.size()), 2));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowBoostGain, versionHint }, "Low Boost",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::lowCutFrequency, versionHint }, "Low Atten Freq",
        juce::StringArray (lowFrequencyNames, (int) lowFrequencies.size()), 2));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCutGain, versionHint }, "Low Atten",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::highBoostFrequency, versionHint }, "High Boost Freq",
        juce::StringArray (highBoostFrequencyNames, (int) highBoostFrequencies.size()), 3));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highBoostGain, versionHint }, "High Boost",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highBandwidth, versionHint }, "Bandwidth",
        juce::NormalisableRange<float> { 0.0f, 10.0f, 0.01f }, 5.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int)
                                          {
                                              return juce::String (value, 1);
                                          })));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::highCutFrequency, versionHint }, "High Atten Freq",
        juce::StringArray (highCutFrequencyNames, (int) highCutFrequencies.size()), 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::highCutGain, versionHint }, "High Atten",
        gainRange, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstPultecEQAudioProcessor::MyFirstPultecEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    lowBoostFrequencyParameter  = apvts.getRawParameterValue (ParamIDs::lowBoostFrequency);
    lowBoostGainParameter       = apvts.getRawParameterValue (ParamIDs::lowBoostGain);
    lowCutFrequencyParameter    = apvts.getRawParameterValue (ParamIDs::lowCutFrequency);
    lowCutGainParameter         = apvts.getRawParameterValue (ParamIDs::lowCutGain);
    highBoostFrequencyParameter = apvts.getRawParameterValue (ParamIDs::highBoostFrequency);
    highBoostGainParameter      = apvts.getRawParameterValue (ParamIDs::highBoostGain);
    highBandwidthParameter      = apvts.getRawParameterValue (ParamIDs::highBandwidth);
    highCutFrequencyParameter   = apvts.getRawParameterValue (ParamIDs::highCutFrequency);
    highCutGainParameter        = apvts.getRawParameterValue (ParamIDs::highCutGain);
    driveParameter              = apvts.getRawParameterValue (ParamIDs::drive);
    outputParameter             = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter             = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPultecEQAudioProcessor::~MyFirstPultecEQAudioProcessor() = default;

//==============================================================================
void MyFirstPultecEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLowBoost.reset (sampleRate, 0.02);
    smoothedLowBoost.setCurrentAndTargetValue (lowBoostGainParameter->load());

    smoothedLowCut.reset (sampleRate, 0.02);
    smoothedLowCut.setCurrentAndTargetValue (lowCutGainParameter->load());

    smoothedHighBoost.reset (sampleRate, 0.02);
    smoothedHighBoost.setCurrentAndTargetValue (highBoostGainParameter->load());

    smoothedHighCut.reset (sampleRate, 0.02);
    smoothedHighCut.setCurrentAndTargetValue (highCutGainParameter->load());

    smoothedBandwidth.reset (sampleRate, 0.02);
    smoothedBandwidth.setCurrentAndTargetValue (highBandwidthParameter->load());

    smoothedDrive.reset (sampleRate, 0.02);
    smoothedDrive.setCurrentAndTargetValue (driveParameter->load());

    smoothedOutput.reset (sampleRate, 0.02);
    smoothedOutput.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    currentBands = readBands();
    applyCoefficients (true, 0);
}

void MyFirstPultecEQAudioProcessor::releaseResources()
{
}

bool MyFirstPultecEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
MyFirstPultecEQAudioProcessor::Bands MyFirstPultecEQAudioProcessor::readBands() const noexcept
{
    Bands bands;

    bands.lowBoostHz = (double) lowFrequencies[(size_t) choiceIndex (lowBoostFrequencyParameter->load(),
                                                                    (int) lowFrequencies.size())];
    bands.lowCutHz = (double) lowFrequencies[(size_t) choiceIndex (lowCutFrequencyParameter->load(),
                                                                  (int) lowFrequencies.size())];
    bands.highBoostHz = (double) highBoostFrequencies[(size_t) choiceIndex (highBoostFrequencyParameter->load(),
                                                                            (int) highBoostFrequencies.size())];
    bands.highCutHz = (double) highCutFrequencies[(size_t) choiceIndex (highCutFrequencyParameter->load(),
                                                                       (int) highCutFrequencies.size())];
    return bands;
}

void MyFirstPultecEQAudioProcessor::applyCoefficients (bool resetState, int advanceBy) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    if (advanceBy > 0)
    {
        smoothedLowBoost.skip (advanceBy);
        smoothedLowCut.skip (advanceBy);
        smoothedHighBoost.skip (advanceBy);
        smoothedHighCut.skip (advanceBy);
        smoothedBandwidth.skip (advanceBy);
    }

    const auto lowBoost  = makeShelf (sampleRate, currentBands.lowBoostHz,
                                      smoothedLowBoost.getCurrentValue(), lowBoostSlope, false);
    const auto lowCut    = makeShelf (sampleRate, currentBands.lowCutHz,
                                      -smoothedLowCut.getCurrentValue(), lowCutSlope, false);
    const auto highBoost = makeShelf (sampleRate, currentBands.highBoostHz,
                                      smoothedHighBoost.getCurrentValue(),
                                      bandwidthToSlope (smoothedBandwidth.getCurrentValue()), true);
    const auto highCut   = makeShelf (sampleRate, currentBands.highCutHz,
                                      -smoothedHighCut.getCurrentValue(), highCutSlope, true);

    for (size_t channel = 0; channel < lowBoostFilters.size(); ++channel)
    {
        lowBoostFilters[channel].setCoefficients (lowBoost.coefficients);
        lowCutFilters[channel].setCoefficients (lowCut.coefficients);
        highBoostFilters[channel].setCoefficients (highBoost.coefficients);
        highCutFilters[channel].setCoefficients (highCut.coefficients);

        // Carrying the previous coefficients' state into the identity (or into
        // a new corner) would leak the old resonance into the output.
        if (resetState || lowBoost.flat)
            lowBoostFilters[channel].reset();

        if (resetState || lowCut.flat)
            lowCutFilters[channel].reset();

        if (resetState || highBoost.flat)
            highBoostFilters[channel].reset();

        if (resetState || highCut.flat)
            highCutFilters[channel].reset();
    }
}

float MyFirstPultecEQAudioProcessor::getResponseDb (double frequency) const noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return 0.0f;

    const auto bands = readBands();

    const auto lowBoost  = makeShelf (sampleRate, bands.lowBoostHz,
                                      lowBoostGainParameter->load(), lowBoostSlope, false);
    const auto lowCut    = makeShelf (sampleRate, bands.lowCutHz,
                                      -lowCutGainParameter->load(), lowCutSlope, false);
    const auto highBoost = makeShelf (sampleRate, bands.highBoostHz,
                                      highBoostGainParameter->load(),
                                      bandwidthToSlope (highBandwidthParameter->load()), true);
    const auto highCut   = makeShelf (sampleRate, bands.highCutHz,
                                      -highCutGainParameter->load(), highCutSlope, true);

    const auto db = magnitudeDb (lowBoost.coefficients, frequency, sampleRate)
                    + magnitudeDb (lowCut.coefficients, frequency, sampleRate)
                    + magnitudeDb (highBoost.coefficients, frequency, sampleRate)
                    + magnitudeDb (highCut.coefficients, frequency, sampleRate)
                    + (double) outputParameter->load();

    return (float) db;
}

//==============================================================================
void MyFirstPultecEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPultecEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstPultecEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto bands = readBands();

    // The corners are not smoothed, so a change resets the filters: carrying
    // the old corner's state into the new coefficients would ring.
    if (std::abs (bands.lowBoostHz - currentBands.lowBoostHz) > 0.5
        || std::abs (bands.lowCutHz - currentBands.lowCutHz) > 0.5
        || std::abs (bands.highBoostHz - currentBands.highBoostHz) > 0.5
        || std::abs (bands.highCutHz - currentBands.highCutHz) > 0.5)
    {
        currentBands = bands;
        applyCoefficients (true, 0);
    }

    smoothedLowBoost.setTargetValue (lowBoostGainParameter->load());
    smoothedLowCut.setTargetValue (lowCutGainParameter->load());
    smoothedHighBoost.setTargetValue (highBoostGainParameter->load());
    smoothedHighCut.setTargetValue (highCutGainParameter->load());
    smoothedBandwidth.setTargetValue (highBandwidthParameter->load());
    smoothedDrive.setTargetValue (driveParameter->load());
    smoothedOutput.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, (int) lowBoostFilters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % coefficientInterval == 0)
            applyCoefficients (false, juce::jmin (coefficientInterval, numSamples - sample));

        const auto driveDb = smoothedDrive.getNextValue();
        const auto driveGain = driveDb > 1.0e-3f ? juce::Decibels::decibelsToGain (driveDb) : 0.0f;
        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutput.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry = buffer.getSample (channel, sample);

            auto processed = lowBoostFilters[index].processSample (dry);
            processed = lowCutFilters[index].processSample (processed);
            processed = highBoostFilters[index].processSample (processed);
            processed = highCutFilters[index].processSample (processed);

            // tanh() divided by its own drive keeps the small-signal gain at
            // unity, so the control adds harmonics without a level jump.
            if (driveGain > 0.0f)
                processed = std::tanh (processed * driveGain) / driveGain;

            processed *= outputGain;

            buffer.setSample (channel, sample, dry + wet * (processed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPultecEQAudioProcessor::createEditor()
{
    return new MyFirstPultecEQAudioProcessorEditor (*this);
}

bool MyFirstPultecEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPultecEQAudioProcessor::getName() const
{
    return "MyFirstPultecEQ";
}

bool MyFirstPultecEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstPultecEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstPultecEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstPultecEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstPultecEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstPultecEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstPultecEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstPultecEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstPultecEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPultecEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstPultecEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPultecEQAudioProcessor();
}
