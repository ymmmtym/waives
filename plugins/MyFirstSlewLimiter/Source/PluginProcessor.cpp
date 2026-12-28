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

    constexpr double smoothingSeconds = 0.02;

    // A sine of amplitude 1 at `rate` hertz changes by this much between two
    // samples, which is what the parameter is expressed in.
    constexpr float smallestStep = 1.0e-5f;
    constexpr float largestStep = 4.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSlewLimiterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Slew Rate",
        makeLogRange (300.0f, 20000.0f, 4000.0f), 4000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::shape, versionHint }, "Shape",
        juce::StringArray { "Hard", "Soft" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSlewLimiterAudioProcessor::MyFirstSlewLimiterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter   = apvts.getRawParameterValue (ParamIDs::rate);
    shapeParameter  = apvts.getRawParameterValue (ParamIDs::shape);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSlewLimiterAudioProcessor::~MyFirstSlewLimiterAudioProcessor() = default;

//==============================================================================
void MyFirstSlewLimiterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedRate.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedRate.setCurrentAndTargetValue (rateParameter->load());
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    previousOutput.fill (0.0f);
    currentMaxStep.store (0.0f, std::memory_order_relaxed);
}

void MyFirstSlewLimiterAudioProcessor::releaseResources()
{
}

bool MyFirstSlewLimiterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSlewLimiterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSlewLimiterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSlewLimiterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), (int) previousOutput.size());

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    smoothedRate.setTargetValue (rateParameter->load());

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed
                                    ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));

    const auto soft = juce::jlimit (0, 1, (int) std::lround (shapeParameter->load())) == 1;
    const auto radiansPerSample = (float) (2.0 * juce::MathConstants<double>::pi / sampleRate);

    auto lastStep = currentMaxStep.load (std::memory_order_relaxed);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto maxStep = juce::jlimit (smallestStep, largestStep,
                                          smoothedRate.getNextValue() * radiansPerSample);
        lastStep = maxStep;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            auto& previous = previousOutput[(size_t) channel];
            const auto delta = dry - previous;

            // Anything inside the limit is copied, not recomputed as
            // previous + delta, so material below the slew rate stays
            // bit-exact. Outside it, hard mode clamps and soft mode passes the
            // difference through a saturator that shares the same bound, so the
            // edge is rounded instead of kinked.
            float limited = dry;

            if (delta > maxStep)
                limited = soft ? previous + maxStep * std::tanh (delta / maxStep)
                               : previous + maxStep;
            else if (delta < -maxStep)
                limited = soft ? previous + maxStep * std::tanh (delta / maxStep)
                               : previous - maxStep;

            previous = limited;
            buffer.setSample (channel, sample, dry + wet * (limited - dry));
        }
    }

    currentMaxStep.store (lastStep, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSlewLimiterAudioProcessor::createEditor()
{
    return new MyFirstSlewLimiterAudioProcessorEditor (*this);
}

bool MyFirstSlewLimiterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSlewLimiterAudioProcessor::getName() const
{
    return "MyFirstSlewLimiter";
}

bool MyFirstSlewLimiterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSlewLimiterAudioProcessor::producesMidi() const { return false; }
bool MyFirstSlewLimiterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSlewLimiterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstSlewLimiterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSlewLimiterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSlewLimiterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSlewLimiterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSlewLimiterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSlewLimiterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSlewLimiterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSlewLimiterAudioProcessor();
}
