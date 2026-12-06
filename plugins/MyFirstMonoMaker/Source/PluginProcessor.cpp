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

    juce::String formatHertz (float hertz, int) { return juce::String (hertz, 0) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // Retuning costs a handful of trig calls, so it runs at this interval
    // instead of every sample; 32 samples at 48 kHz is under a millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMonoMakerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::frequency, versionHint }, "Frequency",
        makeLogRange (20.0f, 500.0f, 100.0f), 120.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::amount, versionHint }, "Amount",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::slope, versionHint }, "Slope",
        juce::StringArray { "24 dB/oct", "48 dB/oct" }, 0));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::monitor, versionHint }, "Monitor",
        juce::StringArray { "Full", "Low band", "High band" }, 0));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMonoMakerAudioProcessor::MyFirstMonoMakerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency);
    amountParameter    = apvts.getRawParameterValue (ParamIDs::amount);
    slopeParameter     = apvts.getRawParameterValue (ParamIDs::slope);
    monitorParameter   = apvts.getRawParameterValue (ParamIDs::monitor);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMonoMakerAudioProcessor::~MyFirstMonoMakerAudioProcessor() = default;

//==============================================================================
void MyFirstMonoMakerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedFrequency.reset (sampleRate, smoothingSeconds);
    smoothedAmount.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedFrequency.setCurrentAndTargetValue (frequencyParameter->load());
    smoothedAmount.setCurrentAndTargetValue (amountParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    crossover.prepare (sampleRate);
    crossover.setParameters ((double) frequencyParameter->load(),
                             static_cast<waives::monomaker::Slope> (
                                 (int) std::lround (slopeParameter->load())));
}

void MyFirstMonoMakerAudioProcessor::releaseResources()
{
}

bool MyFirstMonoMakerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMonoMakerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                   juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMonoMakerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                           juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMonoMakerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                      bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    const auto slope = static_cast<waives::monomaker::Slope> (
        juce::jlimit (0, 1, (int) std::lround (slopeParameter->load())));
    const auto monitor = juce::jlimit (0, 2, (int) std::lround (monitorParameter->load()));

    smoothedFrequency.setTargetValue (frequencyParameter->load());
    smoothedAmount.setTargetValue (juce::jlimit (0.0f, 1.0f, amountParameter->load() * 0.01f));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    // The mono collapse only exists for stereo; a mono buffer has no side
    // signal to remove.
    const auto canCollapse = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto frequency = smoothedFrequency.getNextValue();
        const auto amount = smoothedAmount.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        if (sample % retuneInterval == 0)
            crossover.setParameters ((double) frequency, slope);

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = canCollapse ? buffer.getSample (1, sample) : dryLeft;

        float lowLeft = 0.0f, highLeft = 0.0f;
        crossover.processSample (0, dryLeft, lowLeft, highLeft);

        float lowRight = 0.0f, highRight = 0.0f;

        if (canCollapse)
            crossover.processSample (1, dryRight, lowRight, highRight);

        auto outLeft = dryLeft;
        auto outRight = dryRight;

        if (canCollapse)
        {
            // The low band replaced by its mono sum. Blending the whole
            // processed signal against the dry one keeps amount = 0 exactly
            // transparent and makes amount = 1 a full collapse.
            // The monitor is a solo, so it ignores a partial amount.
            const auto blend = monitor == 0 ? amount : 1.0f;

            const auto mid = 0.5f * (lowLeft + lowRight);
            auto processedLeft = mid + highLeft;
            auto processedRight = mid + highRight;

            if (monitor == 1)
            {
                processedLeft  = mid;
                processedRight = mid;
            }
            else if (monitor == 2)
            {
                processedLeft  = highLeft;
                processedRight = highRight;
            }

            outLeft  = dryLeft  + blend * (processedLeft  - dryLeft);
            outRight = dryRight + blend * (processedRight - dryRight);
        }

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (canCollapse)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMonoMakerAudioProcessor::createEditor()
{
    return new MyFirstMonoMakerAudioProcessorEditor (*this);
}

bool MyFirstMonoMakerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMonoMakerAudioProcessor::getName() const
{
    return "MyFirstMonoMaker";
}

bool MyFirstMonoMakerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMonoMakerAudioProcessor::producesMidi() const { return false; }
bool MyFirstMonoMakerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMonoMakerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMonoMakerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMonoMakerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMonoMakerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMonoMakerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMonoMakerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMonoMakerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMonoMakerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMonoMakerAudioProcessor();
}
