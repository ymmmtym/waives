#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr int bitDepths[] = { 16, 20, 24 };
    constexpr int numBitDepths = (int) (sizeof (bitDepths) / sizeof (bitDepths[0]));

    int choiceIndex (const std::atomic<float>* parameter, int numChoices) noexcept
    {
        return juce::jlimit (0, numChoices - 1, (int) std::lround (parameter->load()));
    }

    double scaleForDepth (int index) noexcept
    {
        return (double) (1 << (bitDepths[index] - 1));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstDitherAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::bitDepth, versionHint }, "Bit Depth",
        juce::StringArray { "16 bit", "20 bit", "24 bit" }, 2));

    // "Off" still truncates to the chosen depth; it only removes the noise.
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::mode, versionHint }, "Dither",
        juce::StringArray { "Off", "TPDF", "TPDF + Shaping" }, 1));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstDitherAudioProcessor::MyFirstDitherAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    bitDepthParameter = apvts.getRawParameterValue (ParamIDs::bitDepth);
    modeParameter     = apvts.getRawParameterValue (ParamIDs::mode);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstDitherAudioProcessor::~MyFirstDitherAudioProcessor() = default;

//==============================================================================
void MyFirstDitherAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    for (size_t channel = 0; channel < noise.size(); ++channel)
        noise[channel].seed (0x9e3779b9u + (std::uint32_t) (channel + 1) * 0x85ebca6bu);

    resetQuantiserState();
}

void MyFirstDitherAudioProcessor::releaseResources()
{
}

void MyFirstDitherAudioProcessor::resetQuantiserState() noexcept
{
    error1.fill (0.0f);
    error2.fill (0.0f);
}

bool MyFirstDitherAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstDitherAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstDitherAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstDitherAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                   bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), (int) error1.size());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // The quantiser is the last stage of a chain, so bypassing it has to be an
    // exact copy: the host's A/B must not add a single LSB of noise.
    if (forceBypass || bypassParameter->load() > 0.5f)
    {
        resetQuantiserState();
        return;
    }

    const auto scale = scaleForDepth (choiceIndex (bitDepthParameter, numBitDepths));
    const auto mode  = choiceIndex (modeParameter, 3);

    // 16-bit PCM cannot represent +1.0, so the top of the ladder is one LSB
    // below full scale.
    const auto positiveLimit = scale - 1.0;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto* samples = buffer.getWritePointer (channel);
        auto& generator = noise[(size_t) channel];
        auto& previousError = error1[(size_t) channel];
        auto& olderError = error2[(size_t) channel];

        for (int i = 0; i < numSamples; ++i)
        {
            const auto target = (double) samples[i] * scale;

            double dither = 0.0;

            if (mode != 0)
            {
                // Two independent uniform values give a triangular PDF over
                // +/- 1 LSB, which decorrelates the error from the signal.
                const auto first  = (double) generator.next();
                const auto second = (double) generator.next();
                dither = 0.5 * (first - second);
            }

            double shaped = 0.0;

            if (mode == 2)
                shaped = 2.0 * (double) previousError - (double) olderError;

            const auto input = target - shaped;
            const auto quantised = std::clamp (std::round (input + dither),
                                               -scale, positiveLimit);

            olderError = previousError;
            previousError = (float) (quantised - input);

            samples[i] = (float) (quantised / scale);
        }
    }
}

//==============================================================================
int MyFirstDitherAudioProcessor::getBitDepth() const noexcept
{
    return bitDepths[choiceIndex (bitDepthParameter, numBitDepths)];
}

float MyFirstDitherAudioProcessor::getQuantisationStepDb() const noexcept
{
    return (float) (-20.0 * std::log10 (scaleForDepth (choiceIndex (bitDepthParameter,
                                                                   numBitDepths))));
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstDitherAudioProcessor::createEditor()
{
    return new MyFirstDitherAudioProcessorEditor (*this);
}

bool MyFirstDitherAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstDitherAudioProcessor::getName() const
{
    return "MyFirstDither";
}

bool MyFirstDitherAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstDitherAudioProcessor::producesMidi() const { return false; }
bool MyFirstDitherAudioProcessor::isMidiEffect() const { return false; }
double MyFirstDitherAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstDitherAudioProcessor::getNumPrograms() { return 1; }
int MyFirstDitherAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstDitherAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstDitherAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstDitherAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstDitherAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstDitherAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstDitherAudioProcessor();
}
