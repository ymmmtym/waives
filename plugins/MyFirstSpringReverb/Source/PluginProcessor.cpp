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
    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }

    juce::String formatSeconds (float seconds, int) { return juce::String (seconds, 2) + " s"; }

    juce::String formatHertz (float hertz, int)
    {
        const auto rounded = std::round (hertz);

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " kHz";

        return juce::String (rounded, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto numeric = text.trim().getFloatValue();
        return text.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    // Round-trip lengths at 48 kHz, one per spring. The values are close to
    // mutually prime so the four springs never line up into a single echo.
    constexpr std::array<int, 4> baseSpringSamples { 1901, 2203, 2557, 2917 };

    // Short delays inside each feedback loop. Cascading all-passes turns the
    // flat echo into the chirp that gives a spring its metallic "drip".
    constexpr std::array<int, 6> allPassDelaySamples { 37, 53, 71, 89, 113, 149 };

    constexpr float allPassCoefficient = 0.62f;

    constexpr double minimumDecaySeconds = 0.2;
    constexpr double maximumDecaySeconds = 10.0;
    constexpr double minimumTension = 0.7;
    constexpr double maximumTension = 1.3;

    constexpr float silenceFloorDb = -120.0f;

    // Keeps the recursion strictly decaying even at the longest decay and the
    // loosest tension, so rounding can never push it into self-oscillation.
    constexpr float maximumFeedback = 0.9995f;

    // The loops have unity-ish gain once they are ringing, so the input is
    // scaled down to keep a continuous tone near unity at 100 % wet.
    constexpr float inputGain = 0.15f;

    // The springs are driven through a soft clipper; the drive knob only sets
    // how hard the input hits it.
    constexpr float maximumPreGain = 7.0f;

    constexpr float dcBlockerHz = 25.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstSpringReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (0.2f, 10.0f, 1.5f), 2.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        makeLogRange (400.0f, 14000.0f, 2500.0f), 5000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tension, versionHint }, "Tension",
        juce::NormalisableRange<float> { 70.0f, 130.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::drive, versionHint }, "Drive",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstSpringReverbAudioProcessor::MyFirstSpringReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    decayParameter   = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter = apvts.getRawParameterValue (ParamIDs::damping);
    tensionParameter = apvts.getRawParameterValue (ParamIDs::tension);
    driveParameter   = apvts.getRawParameterValue (ParamIDs::drive);
    widthParameter   = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstSpringReverbAudioProcessor::~MyFirstSpringReverbAudioProcessor() = default;

//==============================================================================
void MyFirstSpringReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto rateScale = sampleRate / 48000.0;
    const auto maximumMainLength = (int) std::ceil (baseSpringSamples.back() * maximumTension
                                                    * rateScale) + 4;
    const auto maximumAllPassLength = (int) std::ceil (allPassDelaySamples.back() * rateScale) + 4;

    springLines.prepare (numSprings, maximumMainLength);
    allPassLines.prepare (numSprings * numAllPasses, maximumAllPassLength);

    for (size_t index = 0; index < allPassDelays.size(); ++index)
        allPassDelays[index] = (float) allPassDelaySamples[index] * (float) rateScale;

    dampingState.fill (0.0f);
    dcState.fill (0.0f);
    dcPrevious.fill (0.0f);
    feedbackGains.fill (0.0f);
    wetLevelPeakDb.store (silenceFloorDb, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedTension.reset (sampleRate, rampSeconds);
    smoothedDecay.reset (sampleRate, rampSeconds);
    smoothedDamping.reset (sampleRate, rampSeconds);
    smoothedDrive.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    smoothedTension.setCurrentAndTargetValue (
        juce::jlimit ((float) minimumTension, (float) maximumTension,
                      tensionParameter->load() * 0.01f));
    smoothedDecay.setCurrentAndTargetValue (
        juce::jlimit ((float) minimumDecaySeconds, (float) maximumDecaySeconds,
                      decayParameter->load()));
    smoothedDrive.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 1.0f, driveParameter->load() * 0.01f));

    const auto dampingHz = juce::jlimit (400.0f, juce::jmin (14000.0f, (float) sampleRate * 0.45f),
                                         dampingParameter->load());
    smoothedDamping.setCurrentAndTargetValue (
        (float) std::exp (-2.0 * juce::MathConstants<double>::pi * dampingHz / sampleRate));

    lastRetuneTension = -1.0f;
    lastRetuneDecay   = -1.0f;
}

void MyFirstSpringReverbAudioProcessor::releaseResources()
{
}

bool MyFirstSpringReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstSpringReverbAudioProcessor::retune (double sampleRate, float tension, float decaySeconds)
{
    const auto rateScale = (float) (sampleRate / 48000.0);
    const auto capacity = (float) springLines.getCapacity();

    for (int spring = 0; spring < numSprings; ++spring)
    {
        const auto length = juce::jlimit (2.0f, capacity - 2.0f,
                                          (float) baseSpringSamples[(size_t) spring]
                                              * tension * rateScale);

        // The all-passes sit inside the loop, so they add to the time it takes
        // the energy to come back around.
        auto loopDelay = (double) length;

        for (const auto delay : allPassDelays)
            loopDelay += (double) delay;

        // RT60: the gain that leaves 10^-3 of the energy after the decay time.
        const auto gain = std::pow (10.0, -3.0 * loopDelay / (decaySeconds * sampleRate));
        feedbackGains[(size_t) spring] = juce::jmin (maximumFeedback, (float) gain);
    }
}

//==============================================================================
void MyFirstSpringReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstSpringReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstSpringReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto decayTarget = juce::jlimit ((float) minimumDecaySeconds,
                                           (float) maximumDecaySeconds,
                                           decayParameter->load());
    const auto tensionTarget = juce::jlimit ((float) minimumTension, (float) maximumTension,
                                             tensionParameter->load() * 0.01f);
    const auto driveTarget = juce::jlimit (0.0f, 1.0f, driveParameter->load() * 0.01f);
    const auto width = juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f);

    const auto dampingHz = juce::jlimit (400.0f, juce::jmin (14000.0f, (float) sampleRate * 0.45f),
                                         dampingParameter->load());
    const auto dampingTarget = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                                 * dampingHz / sampleRate);
    const auto dcCoefficient = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                                 * dcBlockerHz / sampleRate);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedTension.setTargetValue (tensionTarget);
    smoothedDecay.setTargetValue (decayTarget);
    smoothedDamping.setTargetValue (dampingTarget);
    smoothedDrive.setTargetValue (driveTarget);

    // Once the bypass fade has reached dry the loops cannot be heard, so skip
    // them instead of running four feedback lines for silence.
    if (bypassed && smoothedWet.getCurrentValue() <= 1.0e-6f)
        return;

    const auto retuneTension = smoothedTension.getCurrentValue();
    const auto retuneDecay = smoothedDecay.getCurrentValue();

    if (std::abs (retuneTension - lastRetuneTension) > 0.001f
        || std::abs (retuneDecay - lastRetuneDecay) > 0.001f)
    {
        retune (sampleRate, retuneTension, retuneDecay);
        lastRetuneTension = retuneTension;
        lastRetuneDecay   = retuneDecay;
    }

    const auto rateScale = (float) (sampleRate / 48000.0);
    float wetPeak = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float input = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            input += buffer.getSample (channel, sample);

        input /= (float) numChannels;

        // The soft clip is part of the sound: a spring is driven by a coil, and
        // the drive knob decides how hard it is hit.
        const auto preGain = 1.0f + maximumPreGain * smoothedDrive.getNextValue();
        const auto driven = std::tanh (input * preGain) / preGain;

        const auto lengthScale = smoothedTension.getNextValue() * rateScale;
        const auto dampingCoefficient = smoothedDamping.getNextValue();

        std::array<float, numSprings> springOutput {};

        for (int spring = 0; spring < numSprings; ++spring)
        {
            auto value = springLines.read (spring, (float) baseSpringSamples[(size_t) spring]
                                                       * lengthScale);

            // Dispersion: a chain of Schroeder all-passes smears the echo into
            // the chirp a spring is known for.
            for (int stage = 0; stage < numAllPasses; ++stage)
            {
                const auto channel = spring * numAllPasses + stage;
                const auto delayed = allPassLines.read (channel, allPassDelays[(size_t) stage]);
                const auto output = delayed - allPassCoefficient * value;
                allPassLines.write (channel, value + allPassCoefficient * output);
                value = output;
            }

            auto& damped = dampingState[(size_t) spring];
            damped = dampingCoefficient * damped + (1.0f - dampingCoefficient) * value;
            value = damped;

            // Keep DC and sub-rumble out of the loop; a real spring cannot carry
            // them and they would otherwise eat headroom.
            const auto highPassed = value - dcPrevious[(size_t) spring]
                                        + dcCoefficient * dcState[(size_t) spring];
            dcPrevious[(size_t) spring] = value;
            dcState[(size_t) spring] = highPassed;
            value = highPassed;

            springOutput[(size_t) spring] = value;
            springLines.write (spring, inputGain * driven + feedbackGains[(size_t) spring] * value);
        }

        springLines.advance();
        allPassLines.advance();

        // Springs 0/1 feed the left side, 2/3 the right. Their different lengths
        // keep the two sides decorrelated without a second network.
        auto wetLeft  = 0.5f * (springOutput[0] + springOutput[1]);
        auto wetRight = 0.5f * (springOutput[2] + springOutput[3]);

        const auto mid  = 0.5f * (wetLeft + wetRight);
        const auto side = 0.5f * (wetLeft - wetRight) * width;
        wetLeft  = mid + side;
        wetRight = mid - side;

        wetPeak = juce::jmax (wetPeak, juce::jmax (std::abs (wetLeft), std::abs (wetRight)));

        const auto wet = smoothedWet.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = numChannels == 1 ? 0.5f * (wetLeft + wetRight)
                                                    : (channel == 0 ? wetLeft : wetRight);

            buffer.setSample (channel, sample, dry * (1.0f - wet) + wetSample * wet);
        }
    }

    waives::dsp::updatePeak (wetLevelPeakDb,
                             juce::Decibels::gainToDecibels (wetPeak, silenceFloorDb));
}

float MyFirstSpringReverbAudioProcessor::getWetLevelDb() const noexcept
{
    return wetLevelPeakDb.exchange (silenceFloorDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstSpringReverbAudioProcessor::createEditor()
{
    return new MyFirstSpringReverbAudioProcessorEditor (*this);
}

bool MyFirstSpringReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstSpringReverbAudioProcessor::getName() const
{
    return "MyFirstSpringReverb";
}

bool MyFirstSpringReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstSpringReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstSpringReverbAudioProcessor::isMidiEffect() const { return false; }
double MyFirstSpringReverbAudioProcessor::getTailLengthSeconds() const { return maximumDecaySeconds; }

//==============================================================================
int MyFirstSpringReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstSpringReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstSpringReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstSpringReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstSpringReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstSpringReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstSpringReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstSpringReverbAudioProcessor();
}
