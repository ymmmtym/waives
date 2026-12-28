#include "PluginProcessor.h"
#include "PluginEditor.h"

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

    juce::String formatHertz (float hertz, int)
    {
        return std::round (hertz) >= 1000.0f
                   ? juce::String (hertz / 1000.0f, 2) + " kHz"
                   : juce::String (hertz, 0) + " Hz";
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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    // Two decimals round-trip through getValueForText(); the default seven
    // significant digits come back one digit off and clap-validator rejects it.
    juce::String formatQ (float q, int) { return juce::String (q, 2); }

    float parsePercent (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }

    juce::String formatRate (float hertz, int) { return juce::String (hertz, 2) + " Hz"; }

    float parseRate (const juce::String& text) { return parseHertz (text); }

    // Retuning the band pass every 32 samples keeps the sweep smooth without
    // three transcendentals per sample.
    constexpr int coefficientInterval = 32;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstRiserAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::source, versionHint }, "Source",
        juce::StringArray { "Noise", "Tone", "Both" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.05f, 2.0f, 0.25f), 0.25f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatRate)
            .withValueFromStringFunction (parseRate)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::startFrequency, versionHint }, "Start",
        makeLogRange (20.0f, 2000.0f, 150.0f), 150.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::endFrequency, versionHint }, "End",
        makeLogRange (200.0f, 20000.0f, 6000.0f), 8000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        makeLogRange (0.5f, 12.0f, 3.0f), 3.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatQ)
            .withValueFromStringFunction ([] (const juce::String& text) { return text.getFloatValue(); })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shape, versionHint }, "Shape",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 50.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level, versionHint }, "Level",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parsePercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstRiserAudioProcessor::MyFirstRiserAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    sourceParameter         = apvts.getRawParameterValue (ParamIDs::source);
    rateParameter           = apvts.getRawParameterValue (ParamIDs::rate);
    startFrequencyParameter = apvts.getRawParameterValue (ParamIDs::startFrequency);
    endFrequencyParameter   = apvts.getRawParameterValue (ParamIDs::endFrequency);
    resonanceParameter      = apvts.getRawParameterValue (ParamIDs::resonance);
    shapeParameter          = apvts.getRawParameterValue (ParamIDs::shape);
    widthParameter          = apvts.getRawParameterValue (ParamIDs::width);
    levelParameter          = apvts.getRawParameterValue (ParamIDs::level);
    mixParameter            = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter         = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstRiserAudioProcessor::~MyFirstRiserAudioProcessor() = default;

//==============================================================================
void MyFirstRiserAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLevelDb.reset (sampleRate, 0.02);
    smoothedLevelDb.setCurrentAndTargetValue (levelParameter->load());

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);

    // Independent seeds give the two channels uncorrelated noise; a mono
    // instance still uses the first one.
    noiseSources[0].seed (0x1234567u);
    noiseSources[1].seed (0x89abcdefu);

    for (auto& filter : bandPassFilters)
        filter.reset();

    tonePhase = 0.0;
    sweepPhase = 0.0;
    sweepPhasePublic.store (0.0f, std::memory_order_relaxed);

    updateSweep (0.0, (double) startFrequencyParameter->load(),
                 (double) endFrequencyParameter->load(),
                 std::pow (4.0, 2.0 * (double) shapeParameter->load() * 0.01 - 1.0),
                 (double) resonanceParameter->load(), sampleRate);
}

void MyFirstRiserAudioProcessor::releaseResources()
{
}

bool MyFirstRiserAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstRiserAudioProcessor::updateSweep (double phase, double startHz, double endHz,
                                              double exponent, double resonanceQ,
                                              double sampleRate) noexcept
{
    if (sampleRate <= 0.0)
        return;

    const auto shaped = std::pow (juce::jlimit (0.0, 1.0, phase), exponent);
    const auto cutoff = juce::jlimit (20.0, sampleRate * 0.45,
                                      startHz * std::pow (endHz / startHz, shaped));

    const auto coefficients = waives::dsp::bandPass (sampleRate, cutoff, resonanceQ);

    for (auto& filter : bandPassFilters)
        filter.setCoefficients (coefficients);

    currentCutoffHz.store ((float) cutoff, std::memory_order_relaxed);
}

//==============================================================================
void MyFirstRiserAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstRiserAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstRiserAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                  bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedLevelDb.setTargetValue (levelParameter->load());

    const auto startHz     = (double) startFrequencyParameter->load();
    const auto endHz       = (double) endFrequencyParameter->load();
    const auto resonanceQ  = (double) resonanceParameter->load();
    const auto exponent    = std::pow (4.0, 2.0 * (double) shapeParameter->load() * 0.01 - 1.0);
    const auto rateHz      = (double) rateParameter->load();
    const auto width       = (double) widthParameter->load() * 0.01;
    const auto sourceIndex = (int) sourceParameter->load();

    const auto incrementPerSample = rateHz / sampleRate;
    const auto toneIncrementBase  = 2.0 * juce::MathConstants<double>::pi / sampleRate;

    const auto channelsToWrite = juce::jmin (numChannels, (int) bandPassFilters.size());

    double cutoff = (double) currentCutoffHz.load (std::memory_order_relaxed);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto phase = sweepPhase;

        if (sample % coefficientInterval == 0)
        {
            updateSweep (phase, startHz, endHz, exponent, resonanceQ, sampleRate);
            cutoff = (double) currentCutoffHz.load (std::memory_order_relaxed);
        }

        const auto levelGain = juce::Decibels::decibelsToGain (smoothedLevelDb.getNextValue());
        const auto mixAmount = smoothedMix.getNextValue();

        // The sweep swells as it climbs, so a cycle starts silent and peaks at
        // the top of the range.
        const auto envelope = (float) phase;

        const auto leftNoise  = noiseSources[0].next();
        const auto rightNoise = noiseSources[1].next();

        const auto correlatedRight = (float) ((1.0 - width) * leftNoise + width * rightNoise);

        tonePhase += cutoff * toneIncrementBase;

        if (tonePhase >= 2.0 * juce::MathConstants<double>::pi)
            tonePhase -= 2.0 * juce::MathConstants<double>::pi;

        const auto toneLeft  = (float) std::sin (tonePhase);
        const auto toneRight = (float) std::sin (tonePhase + width * juce::MathConstants<double>::pi);

        float generatedLeft  = leftNoise;
        float generatedRight = correlatedRight;

        if (sourceIndex == 1)
        {
            generatedLeft  = toneLeft;
            generatedRight = toneRight;
        }
        else if (sourceIndex == 2)
        {
            generatedLeft  = 0.7f * (leftNoise + toneLeft);
            generatedRight = 0.7f * (correlatedRight + toneRight);
        }

        const auto gain = envelope * levelGain;

        generatedLeft  = bandPassFilters[0].processSample (generatedLeft * gain);
        generatedRight = bandPassFilters[1].processSample (generatedRight * gain);

        for (int channel = 0; channel < channelsToWrite; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wet = channel == 0 ? generatedLeft : generatedRight;

            buffer.setSample (channel, sample, dry + mixAmount * (wet - dry));
        }

        sweepPhase += incrementPerSample;

        if (sweepPhase >= 1.0)
            sweepPhase -= 1.0;
    }

    sweepPhasePublic.store ((float) sweepPhase, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstRiserAudioProcessor::createEditor()
{
    return new MyFirstRiserAudioProcessorEditor (*this);
}

bool MyFirstRiserAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstRiserAudioProcessor::getName() const
{
    return "MyFirstRiser";
}

bool MyFirstRiserAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstRiserAudioProcessor::producesMidi() const { return false; }
bool MyFirstRiserAudioProcessor::isMidiEffect() const { return false; }
double MyFirstRiserAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstRiserAudioProcessor::getNumPrograms() { return 1; }
int MyFirstRiserAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstRiserAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstRiserAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstRiserAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstRiserAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstRiserAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstRiserAudioProcessor();
}
