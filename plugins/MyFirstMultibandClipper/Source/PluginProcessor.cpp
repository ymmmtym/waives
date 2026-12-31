#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr int versionHint = 1;
    constexpr double smoothingSeconds = 0.02;

    // Retuning the two crossovers costs a handful of trig calls, so it runs
    // every 32 samples instead of every sample; at 48 kHz that is under a
    // millisecond.
    constexpr int retuneInterval = 32;

    juce::NormalisableRange<float> makeLogRange (float minValue, float maxValue, float centre)
    {
        juce::NormalisableRange<float> range (minValue, maxValue);
        range.setSkewForCentre (centre);
        return range;
    }

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }

    float decibelsToGain (float decibels) { return std::pow (10.0f, decibels / 20.0f); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMultibandClipperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::xoverLow, versionHint }, "Low / Mid Crossover",
        makeLogRange (40.0f, 2000.0f, 250.0f), 250.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::xoverHigh, versionHint }, "Mid / High Crossover",
        makeLogRange (800.0f, 16000.0f, 4000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    struct BandParameter
    {
        const char* driveID;
        const char* ceilingID;
        const char* driveName;
        const char* ceilingName;
    };

    const BandParameter bands[] = {
        { ParamIDs::driveLow,  ParamIDs::ceilingLow,  "Low Drive",   "Low Ceiling" },
        { ParamIDs::driveMid,  ParamIDs::ceilingMid,  "Mid Drive",   "Mid Ceiling" },
        { ParamIDs::driveHigh, ParamIDs::ceilingHigh, "High Drive",  "High Ceiling" },
    };

    for (const auto& band : bands)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { band.driveID, versionHint }, band.driveName,
            juce::NormalisableRange<float> { 0.0f, 24.0f, 0.1f }, 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { band.ceilingID, versionHint }, band.ceilingName,
            juce::NormalisableRange<float> { -24.0f, 0.0f, 0.1f }, 0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dBFS")
                .withStringFromValueFunction (formatDecibels)));
    }

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::knee, versionHint }, "Knee",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMultibandClipperAudioProcessor::MyFirstMultibandClipperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    xoverLowParameter  = apvts.getRawParameterValue (ParamIDs::xoverLow);
    xoverHighParameter = apvts.getRawParameterValue (ParamIDs::xoverHigh);

    driveParameters[waives::multibandclipper::low]   = apvts.getRawParameterValue (ParamIDs::driveLow);
    driveParameters[waives::multibandclipper::mid]   = apvts.getRawParameterValue (ParamIDs::driveMid);
    driveParameters[waives::multibandclipper::high]  = apvts.getRawParameterValue (ParamIDs::driveHigh);

    ceilingParameters[waives::multibandclipper::low]  = apvts.getRawParameterValue (ParamIDs::ceilingLow);
    ceilingParameters[waives::multibandclipper::mid]  = apvts.getRawParameterValue (ParamIDs::ceilingMid);
    ceilingParameters[waives::multibandclipper::high] = apvts.getRawParameterValue (ParamIDs::ceilingHigh);

    kneeParameter   = apvts.getRawParameterValue (ParamIDs::knee);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMultibandClipperAudioProcessor::~MyFirstMultibandClipperAudioProcessor() = default;

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto resetSmoothed = [sampleRate] (auto& smoothed, float value)
    {
        smoothed.reset (sampleRate, smoothingSeconds);
        smoothed.setCurrentAndTargetValue (value);
    };

    const auto lowHz  = xoverLowParameter->load();
    const auto highHz = juce::jmax (xoverHighParameter->load(), lowHz * 1.5f);

    resetSmoothed (smoothedXoverLow, lowHz);
    resetSmoothed (smoothedXoverHigh, highHz);
    resetSmoothed (smoothedKnee, kneeParameter->load() * 0.01f);
    resetSmoothed (smoothedMix, mixParameter->load() * 0.01f);
    resetSmoothed (smoothedOutput, decibelsToGain (outputParameter->load()));

    for (int band = 0; band < waives::multibandclipper::numBands; ++band)
    {
        resetSmoothed (smoothedDrive[(size_t) band],
                       decibelsToGain (driveParameters[(size_t) band]->load()));
        resetSmoothed (smoothedCeiling[(size_t) band],
                       juce::jmax (1.0e-4f, decibelsToGain (ceilingParameters[(size_t) band]->load())));
    }

    engine.prepare (2);
    engine.setCrossovers (sampleRate, (double) lowHz, (double) highHz);
    minGainDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstMultibandClipperAudioProcessor::releaseResources()
{
}

bool MyFirstMultibandClipperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMultibandClipperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMultibandClipperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedXoverLow.setTargetValue (xoverLowParameter->load());
    smoothedXoverHigh.setTargetValue (juce::jmax (xoverHighParameter->load(),
                                                  xoverLowParameter->load() * 1.5f));
    smoothedKnee.setTargetValue (kneeParameter->load() * 0.01f);
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutput.setTargetValue (decibelsToGain (outputParameter->load()));

    for (int band = 0; band < waives::multibandclipper::numBands; ++band)
    {
        smoothedDrive[(size_t) band].setTargetValue (
            decibelsToGain (driveParameters[(size_t) band]->load()));
        smoothedCeiling[(size_t) band].setTargetValue (
            juce::jmax (1.0e-4f, decibelsToGain (ceilingParameters[(size_t) band]->load())));
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutput.getNextValue();

        settings.knee = smoothedKnee.getNextValue();

        for (int band = 0; band < waives::multibandclipper::numBands; ++band)
        {
            settings.drive[(size_t) band] = smoothedDrive[(size_t) band].getNextValue();
            settings.ceiling[(size_t) band] = smoothedCeiling[(size_t) band].getNextValue();
        }

        const auto lowHz  = smoothedXoverLow.getNextValue();
        const auto highHz = smoothedXoverHigh.getNextValue();

        if (sample % retuneInterval == 0)
            engine.setCrossovers (sampleRate, (double) lowHz, (double) highHz);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wet = engine.processSample (channel, dry, settings) * outputGain;

            buffer.setSample (channel, sample, mix * wet + (1.0f - mix) * dry);
        }

        if (sample % retuneInterval == 0)
        {
            const auto& preClip = engine.getPreClipMagnitude();

            for (int band = 0; band < waives::multibandclipper::numBands; ++band)
            {
                const auto pre = preClip[(size_t) band];
                const auto ceiling = settings.ceiling[(size_t) band];

                if (pre > ceiling && pre > 1.0e-6f)
                {
                    const auto reduction = 20.0f * std::log10 (ceiling / pre);
                    auto current = minGainDb.load (std::memory_order_relaxed);

                    while (reduction < current
                           && ! minGainDb.compare_exchange_weak (current, reduction,
                                                                 std::memory_order_relaxed))
                    {
                    }
                }
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMultibandClipperAudioProcessor::createEditor()
{
    return new MyFirstMultibandClipperAudioProcessorEditor (*this);
}

bool MyFirstMultibandClipperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMultibandClipperAudioProcessor::getName() const
{
    return "MyFirstMultibandClipper";
}

bool MyFirstMultibandClipperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMultibandClipperAudioProcessor::producesMidi() const { return false; }
bool MyFirstMultibandClipperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMultibandClipperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMultibandClipperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMultibandClipperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMultibandClipperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMultibandClipperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMultibandClipperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMultibandClipperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMultibandClipperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMultibandClipperAudioProcessor();
}
