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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

    // Below this the input is treated as silence instead of dividing by zero.
    constexpr double energyFloor = 1.0e-12;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstCorrelationMeterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::window, 1 }, "Window",
        makeLogRange (50.0f, 2000.0f, 300.0f), 300.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    return layout;
}

MyFirstCorrelationMeterAudioProcessor::MyFirstCorrelationMeterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    windowParameter = apvts.getRawParameterValue (ParamIDs::window);
}

MyFirstCorrelationMeterAudioProcessor::~MyFirstCorrelationMeterAudioProcessor() = default;

//==============================================================================
void MyFirstCorrelationMeterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    sumLeft = 0.0;
    sumRight = 0.0;
    sumCross = 0.0;

    correlation.store (0.0f, std::memory_order_relaxed);
    stereoWidthPercent.store (0.0f, std::memory_order_relaxed);
}

void MyFirstCorrelationMeterAudioProcessor::releaseResources()
{
}

bool MyFirstCorrelationMeterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstCorrelationMeterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    analyseBlock (buffer);
}

void MyFirstCorrelationMeterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    // A meter keeps reading while the host bypasses the plugin; the audio is
    // never modified either way.
    analyseBlock (buffer);
}

void MyFirstCorrelationMeterAudioProcessor::analyseBlock (const juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // A mono source is its own right channel, so it reads as fully correlated.
    const auto* left = buffer.getReadPointer (0);
    const auto* right = numChannels > 1 ? buffer.getReadPointer (1) : left;

    double blockLeft = 0.0;
    double blockRight = 0.0;
    double blockCross = 0.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto l = (double) left[sample];
        const auto r = (double) right[sample];

        blockLeft  += l * l;
        blockRight += r * r;
        blockCross += l * r;
    }

    // One-pole averaging over the window, applied once per block: the sums stay
    // proportional to the recent energies, which is all the ratios need.
    const auto windowSeconds = juce::jmax (0.01f, windowParameter->load() * 0.001f);
    const auto coefficient = std::exp (-(double) numSamples / ((double) windowSeconds * sampleRate));

    sumLeft  = coefficient * sumLeft  + blockLeft;
    sumRight = coefficient * sumRight + blockRight;
    sumCross = coefficient * sumCross + blockCross;

    const auto crossEnergy = std::sqrt (sumLeft * sumRight);

    const auto normalised = crossEnergy > energyFloor
                                ? (float) juce::jlimit (-1.0, 1.0, sumCross / crossEnergy)
                                : 0.0f;

    const auto midEnergy  = std::sqrt (juce::jmax (0.0, (sumLeft + sumRight + 2.0 * sumCross) * 0.25));
    const auto sideEnergy = std::sqrt (juce::jmax (0.0, (sumLeft + sumRight - 2.0 * sumCross) * 0.25));
    const auto totalEnergy = midEnergy + sideEnergy;

    const auto width = totalEnergy > energyFloor
                           ? (float) (100.0 * sideEnergy / totalEnergy)
                           : 0.0f;

    correlation.store (normalised, std::memory_order_relaxed);
    stereoWidthPercent.store (juce::jlimit (0.0f, 100.0f, width), std::memory_order_relaxed);
}

float MyFirstCorrelationMeterAudioProcessor::getCorrelation() const noexcept
{
    return correlation.load (std::memory_order_relaxed);
}

float MyFirstCorrelationMeterAudioProcessor::getStereoWidthPercent() const noexcept
{
    return stereoWidthPercent.load (std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstCorrelationMeterAudioProcessor::createEditor()
{
    return new MyFirstCorrelationMeterAudioProcessorEditor (*this);
}

bool MyFirstCorrelationMeterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstCorrelationMeterAudioProcessor::getName() const
{
    return "MyFirstCorrelationMeter";
}

bool MyFirstCorrelationMeterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstCorrelationMeterAudioProcessor::producesMidi() const { return false; }
bool MyFirstCorrelationMeterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstCorrelationMeterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstCorrelationMeterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstCorrelationMeterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstCorrelationMeterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstCorrelationMeterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstCorrelationMeterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstCorrelationMeterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstCorrelationMeterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstCorrelationMeterAudioProcessor();
}
