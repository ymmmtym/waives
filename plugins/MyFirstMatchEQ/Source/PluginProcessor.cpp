#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>
#include <complex>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // 16 bands over the audio range: about two thirds of an octave each, fine
    // enough to follow a tonal balance without chasing single notes.
    constexpr float lowestBandHz  = 40.0f;
    constexpr float highestBandHz = 16000.0f;

    // Narrow enough that a 1 kHz tone does not light up the bands two octaves
    // away, which would otherwise learn the same reference-source difference.
    constexpr double analysisQ = 4.0;
    constexpr double applyQ    = 2.0;

    // A band the reference simply does not contain must not blow the output up.
    constexpr float maxCorrectionDb = 12.0f;

    // A band this far below the source's loudest band is measuring leakage
    // rather than a tonal difference, so its correction fades out. The ratio of
    // two leakages is the same as the ratio of the two signals, so without the
    // gate every band a tone leaks into learns the whole difference.
    constexpr float presenceRangeDb = 12.0f;
    constexpr float presenceFadeDb  = 12.0f;

    constexpr float energyTimeSeconds = 0.12f;
    constexpr float curveSmoothing    = 0.2f;
    constexpr float learnSmoothing    = 0.25f;
    constexpr float silentFloorDb     = -90.0f;

    // 16 bells cost 16 trig calls, so retune every 64 samples rather than every
    // sample.
    constexpr int coefficientInterval = 64;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMatchEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::learnReference, versionHint }, "Learn Reference", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::learnSource, versionHint }, "Learn Source", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::clear, versionHint }, "Clear", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMatchEQAudioProcessor::MyFirstMatchEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    learnReferenceParameter = apvts.getRawParameterValue (ParamIDs::learnReference);
    learnSourceParameter    = apvts.getRawParameterValue (ParamIDs::learnSource);
    amountParameter         = apvts.getRawParameterValue (ParamIDs::amount);
    outputParameter         = apvts.getRawParameterValue (ParamIDs::output);
    clearParameter          = apvts.getRawParameterValue (ParamIDs::clear);
    bypassParameter         = apvts.getRawParameterValue (ParamIDs::bypass);

    for (auto& value : publishedCurve)
        value.store (0.0f, std::memory_order_relaxed);
}

MyFirstMatchEQAudioProcessor::~MyFirstMatchEQAudioProcessor() = default;

//==============================================================================
void MyFirstMatchEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedAmount.reset (sampleRate, 0.02);
    smoothedAmount.setCurrentAndTargetValue (amountParameter->load() * 0.01f);

    smoothedOutputDb.reset (sampleRate, 0.02);
    smoothedOutputDb.setCurrentAndTargetValue (outputParameter->load());

    smoothedWet.reset (sampleRate, 0.02);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    energyCoefficient = (float) std::exp (-1.0 / (energyTimeSeconds * sampleRate));

    // Geometric spacing, clamped below Nyquist so a 32 kHz session cannot fold
    // the top band back down.
    const auto top = (float) juce::jmin ((double) highestBandHz, sampleRate * 0.45);
    const auto ratio = std::pow (top / lowestBandHz, 1.0 / (double) (numBands - 1));

    for (int band = 0; band < numBands; ++band)
    {
        const auto frequency = (float) ((double) lowestBandHz * std::pow (ratio, (double) band));
        bandFrequencies[(size_t) band] = frequency;

        analysisFilters[(size_t) band].setCoefficients (
            waives::dsp::bandPass (sampleRate, frequency, analysisQ));
        analysisFilters[(size_t) band].reset();

        for (auto& channel : applyFilters)
        {
            channel[(size_t) band].setCoefficients (waives::dsp::identity());
            channel[(size_t) band].reset();
        }

        bandEnergy[(size_t) band] = 0.0f;
        curveDb[(size_t) band] = 0.0f;
        publishedCurve[(size_t) band].store (0.0f, std::memory_order_relaxed);
    }

    buildBellSolution (sampleRate);
    curveWasFlat = true;
}

void MyFirstMatchEQAudioProcessor::releaseResources()
{
}

bool MyFirstMatchEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
float MyFirstMatchEQAudioProcessor::getBandFrequency (int band) const noexcept
{
    if (band < 0 || band >= numBands)
        return 0.0f;

    return bandFrequencies[(size_t) band];
}

float MyFirstMatchEQAudioProcessor::getCurveDb (int band) const noexcept
{
    if (band < 0 || band >= numBands)
        return 0.0f;

    return publishedCurve[(size_t) band].load (std::memory_order_relaxed);
}

void MyFirstMatchEQAudioProcessor::resetCurves() noexcept
{
    for (int band = 0; band < numBands; ++band)
    {
        referenceDb[(size_t) band] = 0.0f;
        sourceDb[(size_t) band] = 0.0f;
        curveDb[(size_t) band] = 0.0f;
        bandEnergy[(size_t) band] = 0.0f;

        analysisFilters[(size_t) band].reset();

        for (auto& channel : applyFilters)
        {
            channel[(size_t) band].setCoefficients (waives::dsp::identity());
            channel[(size_t) band].reset();
        }

        publishedCurve[(size_t) band].store (0.0f, std::memory_order_relaxed);
    }

    referenceHeld = false;
    sourceHeld = false;
    curveWasFlat = true;
    referenceLearned.store (false, std::memory_order_relaxed);
    sourceLearned.store (false, std::memory_order_relaxed);
}

float MyFirstMatchEQAudioProcessor::responseDb (const waives::dsp::Coefficients& coefficients,
                                               double sampleRate, double frequency) noexcept
{
    const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
    const std::complex<double> z = std::polar (1.0, -omega);

    const auto numerator = (double) coefficients[0]
                           + (double) coefficients[1] * z
                           + (double) coefficients[2] * z * z;
    const auto denominator = 1.0
                             + (double) coefficients[3] * z
                             + (double) coefficients[4] * z * z;

    return (float) (20.0 * std::log10 (juce::jmax (std::abs (numerator / denominator), 1.0e-9)));
}

void MyFirstMatchEQAudioProcessor::buildBellSolution (double sampleRate) noexcept
{
    constexpr auto size = (size_t) numBands;

    std::array<std::array<double, 2 * size>, size> augmented {};

    for (size_t applied = 0; applied < size; ++applied)
    {
        const auto coefficients = waives::dsp::bell (sampleRate,
                                                     (double) bandFrequencies[applied], 1.0, applyQ);

        for (size_t heard = 0; heard < size; ++heard)
            augmented[heard][applied] = (double) responseDb (coefficients, sampleRate,
                                                             (double) bandFrequencies[heard]);

        augmented[applied][size + applied] = 1.0;
    }

    for (size_t column = 0; column < size; ++column)
    {
        const auto pivot = augmented[column][column];

        for (size_t index = 0; index < 2 * size; ++index)
            augmented[column][index] /= pivot;

        for (size_t row = 0; row < size; ++row)
        {
            if (row == column)
                continue;

            const auto factor = augmented[row][column];

            if (std::abs (factor) < 1.0e-12)
                continue;

            for (size_t index = 0; index < 2 * size; ++index)
                augmented[row][index] -= factor * augmented[column][index];
        }
    }

    for (size_t row = 0; row < size; ++row)
        for (size_t column = 0; column < size; ++column)
            bellSolution[row][column] = (float) augmented[row][size + column];
}

void MyFirstMatchEQAudioProcessor::updateCurve (bool learnRef, bool learnSource,
                                               float amountNow) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    std::array<float, (size_t) numBands> target {};
    float loudestSourceDb = silentFloorDb;

    for (int band = 0; band < numBands; ++band)
    {
        const auto index = (size_t) band;
        const auto levelDb = juce::Decibels::gainToDecibels (std::sqrt (bandEnergy[index]),
                                                             silentFloorDb);

        if (learnRef)
        {
            referenceDb[index] += learnSmoothing * (levelDb - referenceDb[index]);
            referenceHeld = true;
        }

        if (learnSource)
        {
            sourceDb[index] += learnSmoothing * (levelDb - sourceDb[index]);
            sourceHeld = true;
        }

        loudestSourceDb = juce::jmax (loudestSourceDb, sourceDb[index]);
    }

    for (int band = 0; band < numBands; ++band)
    {
        const auto index = (size_t) band;

        if (! (referenceHeld && sourceHeld))
        {
            target[index] = 0.0f;
            continue;
        }

        const auto presence = juce::jlimit (0.0f, 1.0f,
                                            (sourceDb[index] - (loudestSourceDb - presenceRangeDb))
                                                / presenceFadeDb);

        target[index] = juce::jlimit (-maxCorrectionDb, maxCorrectionDb,
                                      (referenceDb[index] - sourceDb[index]) * amountNow * presence);
    }

    for (int band = 0; band < numBands; ++band)
    {
        const auto index = (size_t) band;

        curveDb[index] += curveSmoothing * (target[index] - curveDb[index]);
        publishedCurve[index].store (curveDb[index], std::memory_order_relaxed);
    }

    // Sixteen serial bells each lift the bands around them, so applying the
    // curve directly overshoots by several decibels. Solve the overlap instead:
    // the bell gains whose summed response equals the curve at each band centre.
    std::array<float, (size_t) numBands> bellGain {};

    for (size_t band = 0; band < (size_t) numBands; ++band)
    {
        auto gain = 0.0f;

        for (size_t other = 0; other < (size_t) numBands; ++other)
            gain += bellSolution[band][other] * curveDb[other];

        bellGain[band] = juce::jlimit (-2.0f * maxCorrectionDb, 2.0f * maxCorrectionDb, gain);
    }

    auto flat = true;

    for (int band = 0; band < numBands; ++band)
    {
        const auto index = (size_t) band;

        if (std::abs (bellGain[index]) > 1.0e-3f)
            flat = false;

        for (auto& channel : applyFilters)
        {
            if (std::abs (bellGain[index]) <= 1.0e-3f)
                channel[index].setCoefficients (waives::dsp::identity());
            else
                channel[index].setCoefficients (
                    waives::dsp::bell (sampleRate, (double) bandFrequencies[index],
                                       (double) bellGain[index], applyQ));
        }
    }

    // Leaving a non-flat curve for a flat one would otherwise keep the last
    // bell's state and add a small tail to a signal that must pass untouched.
    if (flat && ! curveWasFlat)
    {
        for (auto& channel : applyFilters)
            for (auto& filter : channel)
                filter.reset();
    }

    curveWasFlat = flat;
}

//==============================================================================
void MyFirstMatchEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMatchEQAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMatchEQAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    // Edge triggered: a host that holds Clear at 1.0 must not wipe the learned
    // curves on every block, which would also reset the filters continuously.
    const auto clearHeld = clearParameter->load() > 0.5f;

    if (clearHeld && ! clearWasHeld)
        resetCurves();

    clearWasHeld = clearHeld;

    const auto learnRef = learnReferenceParameter->load() > 0.5f;
    const auto learnSource = learnSourceParameter->load() > 0.5f;

    if (learnRef)
        referenceLearned.store (true, std::memory_order_relaxed);

    if (learnSource)
        sourceLearned.store (true, std::memory_order_relaxed);

    smoothedAmount.setTargetValue (amountParameter->load() * 0.01f);
    smoothedOutputDb.setTargetValue (outputParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto filteredChannels = juce::jmin (numChannels, 2);
    const auto monoChannel = juce::jmin (numChannels - 1, 1);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mono = 0.5f * (buffer.getSample (0, sample)
                                  + buffer.getSample (monoChannel, sample));

        for (int band = 0; band < numBands; ++band)
        {
            const auto index = (size_t) band;
            const auto filtered = analysisFilters[index].processSample (mono);

            bandEnergy[index] = energyCoefficient * bandEnergy[index]
                                + (1.0f - energyCoefficient) * filtered * filtered;
        }

        const auto amountNow = smoothedAmount.getNextValue();

        if (sample % coefficientInterval == 0)
            updateCurve (learnRef, learnSource, amountNow);

        const auto outputGain = juce::Decibels::decibelsToGain (smoothedOutputDb.getNextValue());
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < filteredChannels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);
            const auto dry = samples[sample];

            auto processed = dry;

            for (int band = 0; band < numBands; ++band)
                processed = applyFilters[(size_t) channel][(size_t) band].processSample (processed);

            processed *= outputGain;
            samples[sample] = dry + wet * (processed - dry);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMatchEQAudioProcessor::createEditor()
{
    return new MyFirstMatchEQAudioProcessorEditor (*this);
}

bool MyFirstMatchEQAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMatchEQAudioProcessor::getName() const
{
    return "MyFirstMatchEQ";
}

bool MyFirstMatchEQAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMatchEQAudioProcessor::producesMidi() const { return false; }
bool MyFirstMatchEQAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMatchEQAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMatchEQAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMatchEQAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMatchEQAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMatchEQAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMatchEQAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMatchEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();

    // The learned curves are not parameters, so they ride along in the same
    // value tree as child properties.
    juce::String reference;
    juce::String source;

    for (int band = 0; band < numBands; ++band)
    {
        reference << (band > 0 ? "," : "") << juce::String (referenceDb[(size_t) band], 3);
        source    << (band > 0 ? "," : "") << juce::String (sourceDb[(size_t) band], 3);
    }

    state.setProperty ("reference", reference, nullptr);
    state.setProperty ("source", source, nullptr);
    state.setProperty ("learned", (referenceHeld ? 1 : 0) + (sourceHeld ? 2 : 0), nullptr);

    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMatchEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);

    const auto learned = (int) state.getProperty ("learned", 0);
    referenceHeld = (learned & 1) != 0;
    sourceHeld = (learned & 2) != 0;
    referenceLearned.store (referenceHeld, std::memory_order_relaxed);
    sourceLearned.store (sourceHeld, std::memory_order_relaxed);

    const auto parseCurve = [] (const juce::String& text,
                                std::array<float, (size_t) numBands>& into)
    {
        auto tokens = juce::StringArray::fromTokens (text, ",", "");

        for (int band = 0; band < juce::jmin (numBands, tokens.size()); ++band)
            into[(size_t) band] = tokens[band].getFloatValue();
    };

    parseCurve (state.getProperty ("reference").toString(), referenceDb);
    parseCurve (state.getProperty ("source").toString(), sourceDb);

    state.removeProperty ("reference", nullptr);
    state.removeProperty ("source", nullptr);
    state.removeProperty ("learned", nullptr);

    apvts.replaceState (state);
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMatchEQAudioProcessor();
}
