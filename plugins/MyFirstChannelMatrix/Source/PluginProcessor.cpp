#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    constexpr double smoothingSeconds = 0.02;

    void addGainParameter (juce::AudioProcessorValueTreeState::ParameterLayout& layout,
                           const char* id,
                           const char* name,
                           float defaultValue)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float> { -60.0f, 12.0f, 0.1f }, defaultValue,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstChannelMatrixAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Identity: both straight paths at unity, both cross paths muted.
    addGainParameter (layout, ParamIDs::ll, "L to L", 0.0f);
    addGainParameter (layout, ParamIDs::lr, "L to R", -60.0f);
    addGainParameter (layout, ParamIDs::rl, "R to L", -60.0f);
    addGainParameter (layout, ParamIDs::rr, "R to R", 0.0f);

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::invertLeft, 1 }, "Invert Left", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::invertRight, 1 }, "Invert Right", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, 1 }, "Output",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, 1 }, "Bypass", false));

    return layout;
}

MyFirstChannelMatrixAudioProcessor::MyFirstChannelMatrixAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    llParameter         = apvts.getRawParameterValue (ParamIDs::ll);
    lrParameter         = apvts.getRawParameterValue (ParamIDs::lr);
    rlParameter         = apvts.getRawParameterValue (ParamIDs::rl);
    rrParameter         = apvts.getRawParameterValue (ParamIDs::rr);
    invertLeftParameter = apvts.getRawParameterValue (ParamIDs::invertLeft);
    invertRightParameter = apvts.getRawParameterValue (ParamIDs::invertRight);
    outputParameter     = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter     = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstChannelMatrixAudioProcessor::~MyFirstChannelMatrixAudioProcessor() = default;

//==============================================================================
void MyFirstChannelMatrixAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto* smoothed : { &smoothedLL, &smoothedLR, &smoothedRL, &smoothedRR,
                            &smoothedOutput, &smoothedWet })
        smoothed->reset (sampleRate, smoothingSeconds);

    smoothedLL.setCurrentAndTargetValue (waives::channelmatrix::gainFromDecibels (llParameter->load()));
    smoothedLR.setCurrentAndTargetValue (waives::channelmatrix::gainFromDecibels (lrParameter->load()));
    smoothedRL.setCurrentAndTargetValue (waives::channelmatrix::gainFromDecibels (rlParameter->load()));
    smoothedRR.setCurrentAndTargetValue (waives::channelmatrix::gainFromDecibels (rrParameter->load()));
    smoothedOutput.setCurrentAndTargetValue (
        waives::channelmatrix::gainFromDecibels (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstChannelMatrixAudioProcessor::releaseResources()
{
}

bool MyFirstChannelMatrixAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstChannelMatrixAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstChannelMatrixAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstChannelMatrixAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedLL.setTargetValue (waives::channelmatrix::gainFromDecibels (llParameter->load()));
    smoothedLR.setTargetValue (waives::channelmatrix::gainFromDecibels (lrParameter->load()));
    smoothedRL.setTargetValue (waives::channelmatrix::gainFromDecibels (rlParameter->load()));
    smoothedRR.setTargetValue (waives::channelmatrix::gainFromDecibels (rrParameter->load()));
    smoothedOutput.setTargetValue (
        waives::channelmatrix::gainFromDecibels (outputParameter->load()));

    smoothedWet.setTargetValue (forceBypass || bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    // Polarity is a switch, not a fader: flipping it at a block boundary can
    // click, but a 20 ms gain fade would turn the flip into a dropout. The
    // toggle is left abrupt on purpose; the matrix gains stay smoothed.
    const auto invertLeft  = invertLeftParameter->load() > 0.5f;
    const auto invertRight = invertRightParameter->load() > 0.5f;

    const auto canRoute = numChannels > 1;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto gainLL = smoothedLL.getNextValue();
        const auto gainLR = smoothedLR.getNextValue();
        const auto gainRL = smoothedRL.getNextValue();
        const auto gainRR = smoothedRR.getNextValue();
        const auto gainOut = smoothedOutput.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = canRoute ? buffer.getSample (1, sample) : 0.0f;

        const auto sourceLeft  = invertLeft  ? -dryLeft  : dryLeft;
        const auto sourceRight = invertRight ? -dryRight : dryRight;

        auto outLeft  = (sourceLeft * gainLL + sourceRight * gainRL) * gainOut;
        auto outRight = (sourceLeft * gainLR + sourceRight * gainRR) * gainOut;

        buffer.setSample (0, sample, wet * outLeft + (1.0f - wet) * dryLeft);

        if (canRoute)
            buffer.setSample (1, sample, wet * outRight + (1.0f - wet) * dryRight);
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstChannelMatrixAudioProcessor::createEditor()
{
    return new MyFirstChannelMatrixAudioProcessorEditor (*this);
}

bool MyFirstChannelMatrixAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstChannelMatrixAudioProcessor::getName() const
{
    return "MyFirstChannelMatrix";
}

bool MyFirstChannelMatrixAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstChannelMatrixAudioProcessor::producesMidi() const { return false; }
bool MyFirstChannelMatrixAudioProcessor::isMidiEffect() const { return false; }
double MyFirstChannelMatrixAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstChannelMatrixAudioProcessor::getNumPrograms() { return 1; }
int MyFirstChannelMatrixAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstChannelMatrixAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstChannelMatrixAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstChannelMatrixAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstChannelMatrixAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstChannelMatrixAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstChannelMatrixAudioProcessor();
}
