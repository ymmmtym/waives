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

    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatQ (float value, int)         { return juce::String (value, 1); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDeHummerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::mains, versionHint }, "Mains",
        juce::StringArray { "50 Hz", "60 Hz" }, 0));

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { ParamIDs::harmonics, versionHint }, "Harmonics",
        1, maxHarmonics, 4));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::q, versionHint }, "Q",
        makeLogRange (1.0f, 60.0f, 10.0f), 30.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatQ)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDeHummerAudioProcessor::MyFirstDeHummerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    mainsParameter     = apvts.getRawParameterValue (ParamIDs::mains);
    harmonicsParameter = apvts.getRawParameterValue (ParamIDs::harmonics);
    qParameter         = apvts.getRawParameterValue (ParamIDs::q);
    depthParameter     = apvts.getRawParameterValue (ParamIDs::depth);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDeHummerAudioProcessor::~MyFirstDeHummerAudioProcessor() = default;

//==============================================================================
void MyFirstDeHummerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    for (auto& channel : notches)
        for (auto& biquad : channel)
            biquad.reset();

    notchActive.fill (false);

    smoothedWet.reset (sampleRate, 0.02);
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full notch.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : depthParameter->load() * 0.01f);

    humReductionPeakDb.store (0.0f, std::memory_order_relaxed);
}

void MyFirstDeHummerAudioProcessor::releaseResources()
{
}

bool MyFirstDeHummerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDeHummerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDeHummerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDeHummerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                     bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto fundamental = mainsParameter->load() > 0.5f ? 60.0 : 50.0;
    const auto harmonics = juce::jlimit (1, maxHarmonics, (int) harmonicsParameter->load());
    const auto q = (double) juce::jmax (0.1f, qParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : depthParameter->load() * 0.01f);

    int activeCount = 0;

    for (int index = 0; index < maxHarmonics; ++index)
    {
        const auto frequency = fundamental * (double) (index + 1);
        const auto active = index < harmonics && frequency < sampleRate * 0.45;

        if (active)
        {
            notchCoefficients[(size_t) index] = waives::dsp::notch (sampleRate, frequency, q);

            for (int channel = 0; channel < maxChannels; ++channel)
                notches[(size_t) channel][(size_t) index].setCoefficients (notchCoefficients[(size_t) index]);

            ++activeCount;
        }
        else if (notchActive[(size_t) index])
        {
            // Turning a harmonic off must drop its state too, otherwise the
            // last samples of that notch leak into the dry signal.
            for (int channel = 0; channel < maxChannels; ++channel)
                notches[(size_t) channel][(size_t) index].reset();
        }

        notchActive[(size_t) index] = active;
    }

    double inputEnergy = 0.0;
    double outputEnergy = 0.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);

            auto filtered = dry;

            for (int index = 0; index < activeCount; ++index)
                filtered = notches[(size_t) channel][(size_t) index].processSample (filtered);

            const auto output = dry + wet * (filtered - dry);
            buffer.setSample (channel, sample, output);

            inputEnergy += (double) dry * (double) dry;
            outputEnergy += (double) output * (double) output;
        }
    }

    if (inputEnergy > 1.0e-12 && outputEnergy > 1.0e-12)
    {
        const auto reduction = 10.0 * std::log10 (inputEnergy / outputEnergy);
        waives::dsp::updatePeak (humReductionPeakDb, (float) juce::jmax (0.0, reduction));
    }
}

float MyFirstDeHummerAudioProcessor::getHumReductionDb() const noexcept
{
    return humReductionPeakDb.exchange (0.0f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDeHummerAudioProcessor::createEditor()
{
    return new MyFirstDeHummerAudioProcessorEditor (*this);
}

bool MyFirstDeHummerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDeHummerAudioProcessor::getName() const
{
    return "MyFirstDeHummer";
}

bool MyFirstDeHummerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDeHummerAudioProcessor::producesMidi() const { return false; }
bool MyFirstDeHummerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDeHummerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDeHummerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDeHummerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDeHummerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDeHummerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDeHummerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDeHummerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDeHummerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDeHummerAudioProcessor();
}
