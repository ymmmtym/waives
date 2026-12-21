#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <array>
#include <cmath>

namespace
{
    // Beats per cycle for each entry of the rate list.
    constexpr std::array<double, 5> rateBeats { 1.0, 2.0, 4.0, 8.0, 16.0 };

    enum class Shape { duck = 0, ramp = 1, swell = 2 };

    // 0..1 through the cycle. Every shape returns 0 at the start of the cycle
    // and 1 at the end, so the gain always returns to unity before the next
    // dip; only the recovery curve changes.
    float shapeValue (int shapeIndex, float phase, float curve) noexcept
    {
        const auto p = juce::jlimit (0.0f, 1.0f, phase);
        const auto c = juce::jlimit (0.0f, 1.0f, curve);

        switch ((Shape) shapeIndex)
        {
            case Shape::ramp:
            {
                // curve 0 is an almost instant recovery, 100 % is a long climb.
                const auto exponent = 0.2f + 4.8f * c;
                return std::pow (p, exponent);
            }

            case Shape::swell:
            {
                // S-curve: flat at both ends, steepest in the middle.
                const auto smoothstep = p * p * (3.0f - 2.0f * p);
                const auto exponent = 0.4f + 2.6f * c;
                return std::pow (smoothstep, exponent);
            }

            case Shape::duck:
            default:
            {
                // Exponential recovery, normalised so it reaches 1 at p = 1.
                const auto k = 0.3f + 6.0f * c;
                const auto normaliser = 1.0f - std::exp (-k);

                return normaliser > 1.0e-6f ? (1.0f - std::exp (-k * p)) / normaliser : p;
            }
        }
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatMilliseconds (float ms, int) { return juce::String (ms, 1) + " ms"; }

    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }

    juce::StringArray rateNames() { return { "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars" }; }
    juce::StringArray shapeNames() { return { "Duck", "Ramp", "Swell" }; }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVolumeShaperAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        rateNames(), 0));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::shape, versionHint }, "Shape",
        shapeNames(), 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::curve, versionHint }, "Curve",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::offset, versionHint }, "Offset",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::smooth, versionHint }, "Smooth",
        juce::NormalisableRange<float> { 0.5f, 50.0f, 0.1f }, 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstVolumeShaperAudioProcessor::MyFirstVolumeShaperAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter   = apvts.getRawParameterValue (ParamIDs::rate);
    shapeParameter  = apvts.getRawParameterValue (ParamIDs::shape);
    depthParameter  = apvts.getRawParameterValue (ParamIDs::depth);
    curveParameter  = apvts.getRawParameterValue (ParamIDs::curve);
    offsetParameter = apvts.getRawParameterValue (ParamIDs::offset);
    smoothParameter = apvts.getRawParameterValue (ParamIDs::smooth);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstVolumeShaperAudioProcessor::~MyFirstVolumeShaperAudioProcessor() = default;

//==============================================================================
void MyFirstVolumeShaperAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedDepth.setCurrentAndTargetValue (depthParameter->load() * 0.01f);

    // A session saved with bypass engaged starts silent, so the first block
    // does not ramp down from full wet.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    cyclePhase = 0.0;
    envelope = 1.0f;
    currentGain.store (1.0f, std::memory_order_relaxed);
}

void MyFirstVolumeShaperAudioProcessor::releaseResources()
{
}

bool MyFirstVolumeShaperAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

float MyFirstVolumeShaperAudioProcessor::computeEnvelope (float phaseInCycle) const noexcept
{
    const auto shape = (int) shapeParameter->load();
    const auto curve = curveParameter->load() * 0.01f;
    const auto depth = depthParameter->load() * 0.01f;
    const auto offset = offsetParameter->load() * 0.01f;

    auto phase = phaseInCycle + offset;

    // The cycle end is kept as 1.0: it is the same instant as 0.0, but the
    // envelope jumps there, and the display closes its curve on the last pixel.
    if (phase > 1.0f || phase < 0.0f)
        phase -= std::floor (phase);

    return 1.0f - depth * (1.0f - shapeValue (shape, phase, curve));
}

//==============================================================================
void MyFirstVolumeShaperAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstVolumeShaperAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstVolumeShaperAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    const auto shape = (int) shapeParameter->load();
    const auto curve = curveParameter->load() * 0.01f;
    const auto offset = (double) offsetParameter->load() * 0.01;

    smoothedDepth.setTargetValue (depthParameter->load() * 0.01f);
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto rateIndex = juce::jlimit (0, (int) rateBeats.size() - 1, (int) rateParameter->load());
    const auto cycleBeats = rateBeats[(size_t) rateIndex];

    // Follow the host's timeline when it is running; otherwise free-run at the
    // last tempo we saw so the envelope still moves in a stopped transport.
    auto bpm = lastBpm;
    auto transportValid = false;
    auto ppq = 0.0;

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            if (const auto hostBpm = position->getBpm())
                bpm = juce::jlimit (20.0, 400.0, *hostBpm);

            if (const auto hostPpq = position->getPpqPosition())
            {
                ppq = *hostPpq;
                transportValid = position->getIsPlaying();
            }
        }
    }

    lastBpm = bpm;

    if (transportValid)
    {
        cyclePhase = ppq / cycleBeats;
        cyclePhase -= std::floor (cyclePhase);
    }

    const auto phaseIncrement = (bpm / (60.0 * sampleRate)) / cycleBeats;

    // One-pole coefficient for the requested slew (63 % in `smooth` ms).
    const auto smoothSeconds = juce::jmax (0.0002, (double) smoothParameter->load() * 0.001);
    const auto slewCoefficient = (float) (1.0 - std::exp (-1.0 / (smoothSeconds * sampleRate)));

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto depth = smoothedDepth.getNextValue();
        const auto wet = smoothedWet.getNextValue();

        auto phase = cyclePhase + offset;

        if (phase >= 1.0)
            phase -= 1.0;

        const auto target = 1.0f - depth * (1.0f - shapeValue (shape, (float) phase, curve));
        envelope += (target - envelope) * slewCoefficient;

        const auto gain = juce::jlimit (0.0f, 1.0f, envelope);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto input = buffer.getSample (channel, sample);
            const auto processed = input * gain;

            // Exact endpoints keep the 0 % / 100 % / unity paths bit-transparent.
            const auto output = wet >= 1.0f ? processed
                              : wet <= 0.0f ? input
                                            : input + wet * (processed - input);

            buffer.setSample (channel, sample, output);
        }

        currentGain.store (gain, std::memory_order_relaxed);

        cyclePhase += phaseIncrement;

        if (cyclePhase >= 1.0)
            cyclePhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVolumeShaperAudioProcessor::createEditor()
{
    return new MyFirstVolumeShaperAudioProcessorEditor (*this);
}

bool MyFirstVolumeShaperAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVolumeShaperAudioProcessor::getName() const
{
    return "MyFirstVolumeShaper";
}

bool MyFirstVolumeShaperAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVolumeShaperAudioProcessor::producesMidi() const { return false; }
bool MyFirstVolumeShaperAudioProcessor::isMidiEffect() const { return false; }
double MyFirstVolumeShaperAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstVolumeShaperAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVolumeShaperAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVolumeShaperAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVolumeShaperAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVolumeShaperAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVolumeShaperAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVolumeShaperAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVolumeShaperAudioProcessor();
}
