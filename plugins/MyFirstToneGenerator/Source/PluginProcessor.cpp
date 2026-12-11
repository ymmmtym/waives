#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr double twoPi = 2.0 * 3.14159265358979323846;

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 1000.0f)
            return juce::String (hertz / 1000.0f, 1) + " kHz";

        return juce::String (std::round (hertz), 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    juce::String formatDecibels (float db, int)
    {
        return juce::String (db, 1) + " dB";
    }

    juce::String formatPercent (float percent, int)
    {
        return juce::String (std::round (percent), 0) + " %";
    }
}

float MyFirstToneGeneratorAudioProcessor::PinkFilter::process (float white) noexcept
{
    b0 = 0.99886f * b0 + white * 0.0555179f;
    b1 = 0.99332f * b1 + white * 0.0750759f;
    b2 = 0.96900f * b2 + white * 0.1538520f;
    b3 = 0.86650f * b3 + white * 0.3104856f;
    b4 = 0.55000f * b4 + white * 0.5329522f;
    b5 = -0.7616f * b5 - white * 0.0168980f;

    const auto pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362f;
    b6 = white * 0.115926f;

    return pink * 0.11f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstToneGeneratorAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::waveform, versionHint }, "Waveform",
        juce::StringArray { "Sine", "White Noise", "Pink Noise" }, 0));

    juce::NormalisableRange<float> frequencyRange { 20.0f, 20000.0f, 1.0f };
    frequencyRange.setSkewForCentre (1000.0f);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        frequencyRange, 1000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level, versionHint }, "Level",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstToneGeneratorAudioProcessor::MyFirstToneGeneratorAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    waveformParameter  = apvts.getRawParameterValue (ParamIDs::waveform);
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    levelParameter     = apvts.getRawParameterValue (ParamIDs::level);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    noiseGenerators[0].seed (0x1234567u);
    noiseGenerators[1].seed (0x89abcdefu);
}

MyFirstToneGeneratorAudioProcessor::~MyFirstToneGeneratorAudioProcessor() = default;

//==============================================================================
void MyFirstToneGeneratorAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedFrequency.reset (sampleRate, rampSeconds);
    smoothedGain.reset (sampleRate, rampSeconds);
    smoothedMix.reset (sampleRate, rampSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    smoothedGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (levelParameter->load(), -60.0f));
    // A session saved with bypass engaged starts silent, so the first block
    // does not fade down from the generator.
    smoothedMix.setCurrentAndTargetValue (
        bypassParameter->load() > 0.5f ? 0.0f : mixParameter->load() * 0.01f);

    oscillatorPhase = 0.0;
    pinkFilters = {};
    noiseGenerators[0].seed (0x1234567u);
    noiseGenerators[1].seed (0x89abcdefu);
}

void MyFirstToneGeneratorAudioProcessor::releaseResources()
{
}

bool MyFirstToneGeneratorAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstToneGeneratorAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstToneGeneratorAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstToneGeneratorAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto waveform = (Waveform) juce::jlimit (0, 2,
                                                   (int) std::lround (waveformParameter->load()));

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedGain.setTargetValue (
        juce::Decibels::decibelsToGain (levelParameter->load(), -60.0f));
    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto gain = smoothedGain.getNextValue();
        const auto mix = smoothedMix.getNextValue();
        const auto increment = (double) smoothedFrequency.getNextValue() / sampleRate;

        float sineSample = 0.0f;

        if (waveform == Waveform::sine)
        {
            sineSample = (float) std::sin (twoPi * oscillatorPhase);
            oscillatorPhase += increment;

            if (oscillatorPhase >= 1.0)
                oscillatorPhase -= 1.0;
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto white = noiseGenerators[(size_t) channel].next();

            const auto generator = waveform == Waveform::sine ? sineSample
                                   : waveform == Waveform::whiteNoise ? white
                                                                      : pinkFilters[(size_t) channel].process (white);

            const auto wet = generator * gain;
            const auto dry = buffer.getSample (channel, sample);

            buffer.setSample (channel, sample, dry + mix * (wet - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstToneGeneratorAudioProcessor::createEditor()
{
    return new MyFirstToneGeneratorAudioProcessorEditor (*this);
}

bool MyFirstToneGeneratorAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstToneGeneratorAudioProcessor::getName() const
{
    return "MyFirstToneGenerator";
}

bool MyFirstToneGeneratorAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstToneGeneratorAudioProcessor::producesMidi() const { return false; }
bool MyFirstToneGeneratorAudioProcessor::isMidiEffect() const { return false; }
double MyFirstToneGeneratorAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstToneGeneratorAudioProcessor::getNumPrograms() { return 1; }
int MyFirstToneGeneratorAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstToneGeneratorAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstToneGeneratorAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstToneGeneratorAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstToneGeneratorAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstToneGeneratorAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstToneGeneratorAudioProcessor();
}
