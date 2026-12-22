#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    constexpr double rampSeconds = 0.02;

    // A silicon fuzz clips the positive half at the supply rail and the negative
    // half much earlier; that asymmetry is where the octave-ish, sputtering
    // character comes from. The rails are fixed because the pedal's only gain
    // stage is Drive.
    constexpr float positiveRail = 1.0f;
    constexpr float negativeRail = 0.55f;

    // The asymmetric clipping leaves a DC offset behind; anything below ~15 Hz
    // is removed so the offset cannot thump the next stage.
    constexpr double dcCutoffHz = 15.0;

    constexpr double toneLowestHz  = 600.0;
    constexpr double toneHighestHz = 12000.0;
    constexpr double toneQ = 0.707;

    // Coefficients are refreshed every this many samples instead of per sample.
    constexpr int coefficientInterval = 32;

    double toneCutoffHz (float position) noexcept
    {
        const auto clamped = juce::jlimit (0.0f, 1.0f, position);
        return toneLowestHz * std::pow (toneHighestHz / toneLowestHz, (double) clamped);
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFuzzAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 40.0f, 0.1f }, 18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::level, versionHint }, "Level",
        juce::NormalisableRange<float> { -24.0f, 6.0f, 0.1f }, 0.0f,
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

MyFirstFuzzAudioProcessor::MyFirstFuzzAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    driveParameter  = apvts.getRawParameterValue (ParamIDs::drive);
    toneParameter   = apvts.getRawParameterValue (ParamIDs::tone);
    levelParameter  = apvts.getRawParameterValue (ParamIDs::level);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFuzzAudioProcessor::~MyFirstFuzzAudioProcessor() = default;

//==============================================================================
void MyFirstFuzzAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedDrive.reset (sampleRate, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);
    smoothedLevel.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedDrive.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedTone.setCurrentAndTargetValue (toneParameter->load() * 0.01f);
    smoothedLevel.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (levelParameter->load()));
    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the wet signal.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    dcCoefficient = sampleRate > 0.0
                        ? juce::jlimit (0.0f, 0.9999f,
                                        1.0f - (float) (2.0 * juce::MathConstants<double>::pi
                                                        * dcCutoffHz / sampleRate))
                        : 0.0f;

    const auto coefficients = waives::dsp::lowPass (sampleRate,
                                                    toneCutoffHz (smoothedTone.getCurrentValue()),
                                                    toneQ);

    for (auto& channel : channelState)
    {
        channel.toneFilter.setCoefficients (coefficients);
        channel.toneFilter.reset();
        channel.dcInput  = 0.0f;
        channel.dcOutput = 0.0f;
    }
}

void MyFirstFuzzAudioProcessor::releaseResources()
{
}

bool MyFirstFuzzAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFuzzAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFuzzAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFuzzAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                 bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    smoothedDrive.setTargetValue (juce::Decibels::decibelsToGain (driveParameter->load()));
    smoothedTone.setTargetValue (toneParameter->load() * 0.01f);
    smoothedLevel.setTargetValue (juce::Decibels::decibelsToGain (levelParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto driveGain = smoothedDrive.getNextValue();
        const auto tone      = smoothedTone.getNextValue();
        const auto levelGain = smoothedLevel.getNextValue();
        const auto wet       = smoothedWet.getNextValue();

        if (sample % coefficientInterval == 0)
        {
            const auto coefficients = waives::dsp::lowPass (sampleRate,
                                                            toneCutoffHz (tone),
                                                            toneQ);

            for (int channel = 0; channel < numChannels; ++channel)
                channelState[(size_t) channel].toneFilter.setCoefficients (coefficients);
        }

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto pushed = dry * driveGain;

            // Hard, asymmetric clipping is the fuzz itself.
            const auto clipped = pushed > 0.0f
                                     ? juce::jmin (pushed, positiveRail)
                                     : juce::jmax (pushed, -negativeRail);

            auto& state = channelState[(size_t) channel];

            const auto dcBlocked = clipped - state.dcInput + dcCoefficient * state.dcOutput;
            state.dcInput  = clipped;
            state.dcOutput = dcBlocked;

            const auto toned = state.toneFilter.processSample (dcBlocked);
            const auto wetSample = toned * levelGain;

            // Written so wet == 0 returns the dry sample bit for bit.
            buffer.setSample (channel, sample, dry + wet * (wetSample - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFuzzAudioProcessor::createEditor()
{
    return new MyFirstFuzzAudioProcessorEditor (*this);
}

bool MyFirstFuzzAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFuzzAudioProcessor::getName() const
{
    return "MyFirstFuzz";
}

bool MyFirstFuzzAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFuzzAudioProcessor::producesMidi() const { return false; }
bool MyFirstFuzzAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFuzzAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstFuzzAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFuzzAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFuzzAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFuzzAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFuzzAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFuzzAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFuzzAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFuzzAudioProcessor();
}
