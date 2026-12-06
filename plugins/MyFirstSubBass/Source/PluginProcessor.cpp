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

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatDecibels (float db, int) { return juce::String (db, 1) + " dB"; }

    juce::String formatPercent (float percent, int) { return juce::String (juce::roundToInt (percent)) + " %"; }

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

    // Retuning the three filters costs six trig calls, so it runs every 32
    // samples rather than per sample.
    constexpr int coefficientInterval = 32;

    // Q of 0.707 gives a maximally flat pass band, which is what the detector
    // and the sub output both want.
    constexpr double butterworthQ = 0.7071067811865476;

    // Crossings below this level are noise, not a note.
    constexpr float crossingThreshold = 1.0e-4f;

    // Envelope release: about 1.8 s at 48 kHz, so the flip-flop keeps running
    // through the zero crossings of a low note instead of dropping out between
    // its peaks.
    constexpr float envelopeRelease = 0.9999f;

    // One-pole fade for the silence gate (about 20 ms at 48 kHz). The gate
    // only starts closing once the envelope release (~1.8 s) falls below the
    // crossing threshold.
    constexpr float gateSmoothing = 0.001f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSubBassAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::focus, versionHint }, "Focus",
        makeLogRange (30.0f, 160.0f, 80.0f), 80.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level, versionHint }, "Sub Level",
        juce::NormalisableRange<float> { -60.0f, 6.0f, 0.1f }, -12.0f,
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

MyFirstSubBassAudioProcessor::MyFirstSubBassAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    focusParameter  = apvts.getRawParameterValue (ParamIDs::focus);
    levelParameter  = apvts.getRawParameterValue (ParamIDs::level);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSubBassAudioProcessor::~MyFirstSubBassAudioProcessor() = default;

//==============================================================================
void MyFirstSubBassAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedLevel.reset (sampleRate, 0.02);
    smoothedLevel.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (levelParameter->load()));

    smoothedMix.reset (sampleRate, 0.02);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);

    smoothedBypass.reset (sampleRate, 0.02);
    smoothedBypass.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 1.0f : 0.0f);

    focusFrequency = -1.0f;
    applyCoefficients (focusParameter->load());
    resetSubState();
}

void MyFirstSubBassAudioProcessor::releaseResources()
{
}

bool MyFirstSubBassAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

void MyFirstSubBassAudioProcessor::applyCoefficients (float focusHz) noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    focusFrequency = focusHz;

    const auto lowPass = waives::dsp::lowPass (sampleRate, (double) focusHz, butterworthQ);

    for (size_t channel = 0; channel < detectorFilters.size(); ++channel)
    {
        detectorFilters[channel].setCoefficients (lowPass);
        subFiltersA[channel].setCoefficients (lowPass);
        subFiltersB[channel].setCoefficients (lowPass);
    }
}

void MyFirstSubBassAudioProcessor::resetSubState() noexcept
{
    for (size_t channel = 0; channel < detectorFilters.size(); ++channel)
    {
        detectorFilters[channel].reset();
        subFiltersA[channel].reset();
        subFiltersB[channel].reset();

        flipSign[channel] = 1;
        lastSign[channel] = 0;
        envelope[channel] = 0.0f;
        gateGain[channel] = 0.0f;
    }
}

//==============================================================================
void MyFirstSubBassAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSubBassAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSubBassAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto focus = focusParameter->load();

    if (std::abs (focus - focusFrequency) > 0.01f * juce::jmax (1.0f, focusFrequency))
        applyCoefficients (focus);

    smoothedLevel.setTargetValue (juce::Decibels::decibelsToGain (levelParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedMix.setTargetValue (mixParameter->load() * 0.01f);
    smoothedBypass.setTargetValue (bypassed ? 1.0f : 0.0f);

    const auto processedChannels = juce::jmin (numChannels, (int) detectorFilters.size());

    for (int sample = 0; sample < numSamples; ++sample)
    {
        if (sample % coefficientInterval == 0)
            applyCoefficients (focus);

        const auto level     = smoothedLevel.getNextValue();
        const auto mix       = smoothedMix.getNextValue();
        const auto bypassMix = smoothedBypass.getNextValue();

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry   = buffer.getSample (channel, sample);

            const auto detected = detectorFilters[index].processSample (dry);

            envelope[index] = juce::jmax (std::abs (detected), envelope[index] * envelopeRelease);

            // Toggle on positive-going crossings only: toggling on both would
            // rebuild the input frequency, not halve it.
            if (detected > crossingThreshold && lastSign[index] <= 0)
            {
                flipSign[index] = -flipSign[index];
                lastSign[index] = 1;
            }
            else if (detected < -crossingThreshold)
            {
                lastSign[index] = -1;
            }

            const auto open = envelope[index] > crossingThreshold ? 1.0f : 0.0f;
            gateGain[index] += gateSmoothing * (open - gateGain[index]);

            const auto square = (float) flipSign[index] * gateGain[index];
            const auto sub = subFiltersB[index].processSample (
                subFiltersA[index].processSample (square));

            // At mix 0 the wet term is exactly the dry input; the bypass ramp
            // then crossfades the whole output to that same dry signal.
            const auto wet = dry + mix * level * sub;
            buffer.setSample (channel, sample, wet + bypassMix * (dry - wet));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSubBassAudioProcessor::createEditor()
{
    return new MyFirstSubBassAudioProcessorEditor (*this);
}

bool MyFirstSubBassAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSubBassAudioProcessor::getName() const
{
    return "MyFirstSubBass";
}

bool MyFirstSubBassAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSubBassAudioProcessor::producesMidi() const { return false; }
bool MyFirstSubBassAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSubBassAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstSubBassAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSubBassAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSubBassAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSubBassAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSubBassAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSubBassAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSubBassAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSubBassAudioProcessor();
}
