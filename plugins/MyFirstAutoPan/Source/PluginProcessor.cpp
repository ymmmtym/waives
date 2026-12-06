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
    juce::String formatHertz (float hertz, int)  { return juce::String (hertz, 2) + " Hz"; }
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    // Cycle length in beats for each entry of the division choice parameter.
    constexpr double beatsPerCycle[] = { 4.0, 2.0, 1.0, 0.5, 0.25 };
    constexpr int numDivisions = (int) (sizeof (beatsPerCycle) / sizeof (beatsPerCycle[0]));

    enum Shape { sine = 0, triangle = 1, square = 2 };

    // Bipolar LFO in [-1, 1]. The phase is wrapped here so a caller can pass
    // `phase + offset` without keeping the sum in range.
    float lfoValue (float phase, int shape) noexcept
    {
        phase -= std::floor (phase);

        switch (shape)
        {
            case triangle: return 1.0f - 4.0f * std::abs (phase - 0.5f);
            case square:   return phase < 0.5f ? 1.0f : -1.0f;
            default:       return std::sin (juce::MathConstants<float>::twoPi * phase);
        }
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoPanAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.02f, 10.0f, 0.5f), 0.5f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatHertz (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::sync, versionHint }, "Sync", false));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::division, versionHint }, "Division",
        juce::StringArray { "1/1", "1/2", "1/4", "1/8", "1/16" }, 2));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::shape, versionHint }, "Shape",
        juce::StringArray { "Sine", "Triangle", "Square" }, sine));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::centre, versionHint }, "Center",
        juce::NormalisableRange<float> { -100.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAutoPanAudioProcessor::MyFirstAutoPanAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter     = apvts.getRawParameterValue (ParamIDs::rate);
    syncParameter     = apvts.getRawParameterValue (ParamIDs::sync);
    divisionParameter = apvts.getRawParameterValue (ParamIDs::division);
    shapeParameter    = apvts.getRawParameterValue (ParamIDs::shape);
    depthParameter    = apvts.getRawParameterValue (ParamIDs::depth);
    centreParameter   = apvts.getRawParameterValue (ParamIDs::centre);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoPanAudioProcessor::~MyFirstAutoPanAudioProcessor() = default;

//==============================================================================
void MyFirstAutoPanAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    // Start on the current settings: a session saved with the bypass engaged
    // must not leak a block of the effect before the ramp finishes.
    smoothedDepth.setCurrentAndTargetValue (depthParameter->load() * 0.01f);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // Restarting the LFO in phase makes the first cycle reproducible and keeps
    // a freshly loaded session identical to a fresh instance.
    lfoPhase = 0.0f;
    currentLfoFrequency.store (resolveLfoFrequency(), std::memory_order_relaxed);
}

void MyFirstAutoPanAudioProcessor::releaseResources()
{
}

bool MyFirstAutoPanAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
double MyFirstAutoPanAudioProcessor::resolveLfoFrequency() const
{
    if (syncParameter->load() > 0.5f)
    {
        const auto index = juce::jlimit (0, numDivisions - 1,
                                        (int) std::lround (divisionParameter->load()));

        // A host that reports no tempo (or a stopped transport) still has to
        // produce a sane pan, so 120 BPM is the fallback.
        auto bpm = 120.0;

        if (auto* hostPlayHead = getPlayHead())
        {
            if (const auto position = hostPlayHead->getPosition())
            {
                if (const auto tempo = position->getBpm())
                {
                    if (*tempo > 0.0)
                        bpm = *tempo;
                }
            }
        }

        return juce::jlimit (0.001, 40.0, (bpm / 60.0) / beatsPerCycle[index]);
    }

    return juce::jlimit (0.001, 40.0, (double) rateParameter->load());
}

//==============================================================================
void MyFirstAutoPanAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                 juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoPanAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                         juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstAutoPanAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                    bool forceBypass)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto frequency = resolveLfoFrequency();
    currentLfoFrequency.store (frequency, std::memory_order_relaxed);

    const auto increment = (float) (frequency / sampleRate);
    const auto shape = juce::jlimit ((int) sine, (int) square, (int) std::lround (shapeParameter->load()));
    const auto centre = juce::jlimit (-1.0f, 1.0f, centreParameter->load() * 0.01f);

    smoothedDepth.setTargetValue (depthParameter->load() * 0.01f);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto depth = smoothedDepth.getNextValue();
        const auto wet   = smoothedWet.getNextValue();

        if (numChannels >= 2)
        {
            const auto left  = buffer.getSample (0, sample);
            const auto right = buffer.getSample (1, sample);

            // One pan position drives both channels, so the image moves as a
            // whole instead of the two channels drifting apart.
            const auto pan = juce::jlimit (-1.0f, 1.0f,
                                           centre + depth * lfoValue (lfoPhase, shape));

            // Constant power relative to the centre: both gains are exactly 1 at
            // pan 0, so depth 0 % is a bit-exact pass-through rather than a
            // -3 dB pan law.
            const auto gainLeft  = std::sqrt (1.0f - pan);
            const auto gainRight = std::sqrt (1.0f + pan);

            buffer.setSample (0, sample, left * gainLeft * wet + left * (1.0f - wet));
            buffer.setSample (1, sample, right * gainRight * wet + right * (1.0f - wet));
        }

        // Panning needs two channels; mono is left untouched so the LFO phase
        // keeps running for a later stereo block.
        lfoPhase += increment;

        if (lfoPhase >= 1.0f)
            lfoPhase -= 1.0f;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoPanAudioProcessor::createEditor()
{
    return new MyFirstAutoPanAudioProcessorEditor (*this);
}

bool MyFirstAutoPanAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAutoPanAudioProcessor::getName() const
{
    return "MyFirstAutoPan";
}

bool MyFirstAutoPanAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAutoPanAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoPanAudioProcessor::isMidiEffect() const { return false; }
double MyFirstAutoPanAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAutoPanAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoPanAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoPanAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoPanAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAutoPanAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoPanAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAutoPanAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoPanAudioProcessor();
}
