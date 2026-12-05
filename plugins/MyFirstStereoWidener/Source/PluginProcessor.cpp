#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz < 0.5f)
            return "Off";

        return juce::String (juce::roundToInt (hertz)) + " Hz";
    }

    constexpr double rampSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstStereoWidenerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::bassMono, versionHint }, "Bass Mono",
        juce::NormalisableRange<float> { 0.0f, 300.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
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

MyFirstStereoWidenerAudioProcessor::MyFirstStereoWidenerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    widthParameter    = apvts.getRawParameterValue (ParamIDs::width);
    bassMonoParameter = apvts.getRawParameterValue (ParamIDs::bassMono);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstStereoWidenerAudioProcessor::~MyFirstStereoWidenerAudioProcessor() = default;

//==============================================================================
void MyFirstStereoWidenerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWidth.reset (sampleRate, rampSeconds);
    smoothedBassMono.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedWidth.setCurrentAndTargetValue (widthParameter->load() * 0.01f);
    smoothedBassMono.setCurrentAndTargetValue (bassMonoParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    bassFilter.reset();
    lastBassMonoHz = -1000.0f;
}

void MyFirstStereoWidenerAudioProcessor::releaseResources()
{
}

bool MyFirstStereoWidenerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstStereoWidenerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstStereoWidenerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstStereoWidenerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bassMonoHz = bassMonoParameter->load();
    const auto bassMonoActive = bassMonoHz > 0.5f;

    // Keep the old coefficients while the amount ramps down, so switching bass
    // mono off does not swap the filter under the ramp. Re-enabling updates them
    // while the amount is still zero.
    if (bassMonoActive && std::abs (bassMonoHz - lastBassMonoHz) > 0.01f)
    {
        bassFilter.setCoefficients (waives::dsp::lowPass (sampleRate, bassMonoHz, 0.707));
        lastBassMonoHz = bassMonoHz;
    }

    smoothedWidth.setTargetValue (widthParameter->load() * 0.01f);
    smoothedBassMono.setTargetValue (bassMonoActive ? 1.0f : 0.0f);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto width      = smoothedWidth.getNextValue();
        const auto bassAmount = smoothedBassMono.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wet        = smoothedWet.getNextValue();

        if (numChannels >= 2)
        {
            const auto left  = buffer.getSample (0, sample);
            const auto right = buffer.getSample (1, sample);

            // Express the side signal relative to the untouched L/R pair so
            // width 100 % and bass mono off is an exact pass-through.
            const auto side       = (left - right) * 0.5f;
            const auto lowSide    = bassFilter.processSample (side);
            const auto shapedSide = side - bassAmount * lowSide;
            const auto delta      = width * shapedSide - side;

            const auto wetLeft  = (left + delta) * outputGain;
            const auto wetRight = (right - delta) * outputGain;

            buffer.setSample (0, sample, wetLeft * wet + left * (1.0f - wet));
            buffer.setSample (1, sample, wetRight * wet + right * (1.0f - wet));
        }
        else
        {
            // Width is a stereo-only control; mono still gets output and mix.
            const auto dry = buffer.getSample (0, sample);
            buffer.setSample (0, sample, dry * outputGain * wet + dry * (1.0f - wet));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstStereoWidenerAudioProcessor::createEditor()
{
    return new MyFirstStereoWidenerAudioProcessorEditor (*this);
}

bool MyFirstStereoWidenerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstStereoWidenerAudioProcessor::getName() const
{
    return "MyFirstStereoWidener";
}

bool MyFirstStereoWidenerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstStereoWidenerAudioProcessor::producesMidi() const { return false; }
bool MyFirstStereoWidenerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstStereoWidenerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstStereoWidenerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstStereoWidenerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstStereoWidenerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstStereoWidenerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstStereoWidenerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstStereoWidenerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstStereoWidenerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstStereoWidenerAudioProcessor();
}
