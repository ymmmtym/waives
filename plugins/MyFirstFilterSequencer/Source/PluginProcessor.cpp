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

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 1) + " ms";
    }

    // The step value is a position on a log scale, so 50 % sits at the
    // geometric centre of the range rather than at 6 kHz.
    constexpr float minimumCutoffHz = 60.0f;
    constexpr float maximumCutoffHz = 12000.0f;

    constexpr float minimumQ = 0.7f;
    constexpr float maximumQ = 12.0f;

    // Four voices of a musical default pattern, repeated over the sixteen
    // steps: the pattern is audible as soon as the plugin is inserted.
    constexpr float defaultStepPercent = 45.0f;

    // Retuning a state variable filter is cheap, but doing it every sample is
    // wasteful; 16 samples (0.33 ms at 48 kHz) is far below any audible step.
    constexpr int coefficientInterval = 16;

    const std::array<double, 6> beatsPerStep { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 };
    const std::array<int, 3> stepCounts { 4, 8, 16 };

    constexpr double fallbackTempo = 120.0;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFilterSequencerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        juce::StringArray { "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T" }, 2));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::steps, versionHint }, "Steps",
        juce::StringArray { "4", "8", "16" }, 2));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::mode, versionHint }, "Mode",
        juce::StringArray { "Low Pass", "High Pass", "Band Pass" }, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::glide, versionHint }, "Glide",
        makeLogRange (0.5f, 200.0f, 12.0f), 12.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    // A gentle four-note figure: the pattern reads as movement, not noise.
    const std::array<float, ParamIDs::maxSteps> defaults { 30.0f, 70.0f, 45.0f, 85.0f,
                                                          30.0f, 70.0f, 45.0f, 85.0f,
                                                          30.0f, 70.0f, 45.0f, 85.0f,
                                                          30.0f, 70.0f, 45.0f, 85.0f };

    for (int index = 0; index < ParamIDs::maxSteps; ++index)
    {
        const auto value = index < (int) defaults.size() ? defaults[(size_t) index]
                                                        : defaultStepPercent;

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::stepID (index), versionHint },
            "Step " + juce::String (index + 1),
            juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, value,
            juce::AudioParameterFloatAttributes().withLabel ("%")
                .withStringFromValueFunction (formatPercent)));
    }

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFilterSequencerAudioProcessor::MyFirstFilterSequencerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter      = apvts.getRawParameterValue (ParamIDs::rate);
    stepsParameter     = apvts.getRawParameterValue (ParamIDs::steps);
    modeParameter      = apvts.getRawParameterValue (ParamIDs::mode);
    glideParameter     = apvts.getRawParameterValue (ParamIDs::glide);
    resonanceParameter = apvts.getRawParameterValue (ParamIDs::resonance);
    driveParameter     = apvts.getRawParameterValue (ParamIDs::drive);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);

    for (int index = 0; index < ParamIDs::maxSteps; ++index)
        stepParameters[(size_t) index] = apvts.getRawParameterValue (ParamIDs::stepID (index));
}

MyFirstFilterSequencerAudioProcessor::~MyFirstFilterSequencerAudioProcessor() = default;

//==============================================================================
void MyFirstFilterSequencerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    for (auto& filter : filters)
        filter.reset();

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedDrive.reset (sampleRate, rampSeconds);

    glideMilliseconds = juce::roundToInt (juce::jlimit (0.5f, 200.0f, glideParameter->load()));
    smoothedStep.reset (sampleRate, glideMilliseconds * 0.001);

    stepIndex = 0;
    stepCounter = 0.0;
    activeStepCount = stepCounts[(size_t) juce::jlimit (0, 2, juce::roundToInt (stepsParameter->load()))];

    const auto startStep = stepParameters[0]->load() * 0.01f;

    smoothedStep.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, startStep));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedDrive.setCurrentAndTargetValue (
        1.0f + juce::jlimit (0.0f, 1.0f, driveParameter->load() * 0.01f) * 7.0f);

    activeStep.store (0, std::memory_order_relaxed);
}

void MyFirstFilterSequencerAudioProcessor::releaseResources()
{
}

bool MyFirstFilterSequencerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFilterSequencerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFilterSequencerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFilterSequencerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                           bool forceBypass)
{
    // The drive stage can leave subnormals behind on silence, and some hosts
    // validate that a plugin never emits them.
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f
                                    : juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    smoothedWet.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedDrive.setTargetValue (
        1.0f + juce::jlimit (0.0f, 1.0f, driveParameter->load() * 0.01f) * 7.0f);

    const auto glideNow = juce::roundToInt (juce::jlimit (0.5f, 200.0f, glideParameter->load()));

    if (glideNow != glideMilliseconds)
    {
        glideMilliseconds = glideNow;
        smoothedStep.reset (sampleRate, glideMilliseconds * 0.001);
    }

    activeStepCount = stepCounts[(size_t) juce::jlimit (0, 2, juce::roundToInt (stepsParameter->load()))];

    if (stepIndex >= activeStepCount)
    {
        stepIndex = 0;
        stepCounter = 0.0;
        smoothedStep.setTargetValue (juce::jlimit (0.0f, 1.0f,
                                                  stepParameters[0]->load() * 0.01f));
    }

    const auto mode = juce::jlimit (0, 2, juce::roundToInt (modeParameter->load()));
    const auto beats = beatsPerStep[(size_t) juce::jlimit (0, 5, juce::roundToInt (rateParameter->load()))];

    auto tempo = fallbackTempo;

    if (auto* playHead = getPlayHead())
    {
        if (const auto position = playHead->getPosition())
        {
            if (const auto hostTempo = position->getBpm())
                tempo = juce::jlimit (20.0, 400.0, *hostTempo);
        }
    }

    const auto samplesPerStep = juce::jmax (1.0, (60.0 / tempo) * beats * sampleRate);

    const auto resonance = juce::jlimit (0.0f, 1.0f, resonanceParameter->load() * 0.01f);
    const auto q = minimumQ * std::pow (maximumQ / minimumQ, resonance);
    const auto damping = 1.0f / q;

    // Keep the starting coefficients in step with the value the smoother is
    // already sitting on, so the first block is not tuned to a stale cutoff.
    auto normalisedStep = smoothedStep.getCurrentValue();
    auto cutoff = minimumCutoffHz * std::pow (maximumCutoffHz / minimumCutoffHz, normalisedStep);
    auto g = std::tan (juce::MathConstants<float>::pi
                       * juce::jmin (cutoff, (float) (sampleRate * 0.45)) / (float) sampleRate);
    auto coefficientCountdown = coefficientInterval;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        normalisedStep = smoothedStep.getNextValue();

        if (--coefficientCountdown <= 0)
        {
            coefficientCountdown = coefficientInterval;

            cutoff = minimumCutoffHz * std::pow (maximumCutoffHz / minimumCutoffHz,
                                                 juce::jlimit (0.0f, 1.0f, normalisedStep));
            g = std::tan (juce::MathConstants<float>::pi
                          * juce::jmin (cutoff, (float) (sampleRate * 0.45)) / (float) sampleRate);
        }

        stepCounter += 1.0;

        if (stepCounter >= samplesPerStep)
        {
            stepCounter -= samplesPerStep;
            stepIndex = (stepIndex + 1) % activeStepCount;
            smoothedStep.setTargetValue (
                juce::jlimit (0.0f, 1.0f, stepParameters[(size_t) stepIndex]->load() * 0.01f));
            activeStep.store (stepIndex, std::memory_order_relaxed);
        }

        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto driveGain = smoothedDrive.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto filtered = filters[(size_t) juce::jmin (channel, 1)].process (dry, g, damping, mode);

            // Dividing by the pre-gain keeps 0 % drive at unity: the saturator
            // only shapes the peaks it also raises.
            const auto driven = std::tanh (filtered * driveGain) / driveGain;

            // Output trims the effect, not the dry side, so a bypassed or 0 %
            // mix instance returns the input whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + driven * wet * outputGain);
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFilterSequencerAudioProcessor::createEditor()
{
    return new MyFirstFilterSequencerAudioProcessorEditor (*this);
}

bool MyFirstFilterSequencerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFilterSequencerAudioProcessor::getName() const
{
    return "MyFirstFilterSequencer";
}

bool MyFirstFilterSequencerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFilterSequencerAudioProcessor::producesMidi() const { return false; }
bool MyFirstFilterSequencerAudioProcessor::isMidiEffect() const { return false; }

// A resonant filter rings briefly after the input stops.
double MyFirstFilterSequencerAudioProcessor::getTailLengthSeconds() const { return 0.5; }

//==============================================================================
int MyFirstFilterSequencerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFilterSequencerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFilterSequencerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFilterSequencerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFilterSequencerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFilterSequencerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFilterSequencerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFilterSequencerAudioProcessor();
}
