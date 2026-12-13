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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 1) + " ms";
    }

    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }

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

    // Round-trip lengths in samples at 48 kHz, close to mutually prime so the
    // four combs never line up into a single echo.
    constexpr std::array<int, 4> combBaseSamples { 1557, 1617, 1491, 1422 };
    constexpr std::array<int, 2> allPassBaseSamples { 225, 556 };

    // The right-hand network runs this many samples longer, which is enough to
    // decorrelate the sides without making them sound like two different rooms.
    constexpr int rightSideOffset = 23;

    constexpr float allPassCoefficient = 0.7f;

    // Four combs at unity-ish feedback would overload the output, so the input
    // is scaled down and the summed combs are averaged back.
    constexpr float inputGain = 0.04f;
    constexpr float combSumScale = 0.25f;

    // Keeps every comb strictly decaying, even at the longest decay time.
    constexpr float maximumFeedback = 0.9995f;

    constexpr double minimumDecaySeconds = 0.2;
    constexpr double maximumDecaySeconds = 10.0;
    constexpr double maximumPredelayMs = 100.0;

    // Fast enough to follow a drum hit, slow enough not to chatter on a single
    // cycle of low frequency content.
    constexpr double detectorReleaseSeconds = 0.01;

    constexpr double gateAttackSeconds = 0.0005;

    constexpr float dcBlockerHz = 20.0f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGatedReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (0.2f, 10.0f, 1.5f), 2.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        makeLogRange (400.0f, 14000.0f, 2500.0f), 6000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::predelay, versionHint }, "Pre-delay",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::threshold, versionHint }, "Threshold",
        juce::NormalisableRange<float> { -60.0f, 0.0f, 0.1f }, -30.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hold, versionHint }, "Hold",
        juce::NormalisableRange<float> { 0.0f, 500.0f, 1.0f }, 60.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::release, versionHint }, "Release",
        makeLogRange (5.0f, 500.0f, 60.0f), 80.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (formatMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 40.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstGatedReverbAudioProcessor::MyFirstGatedReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    decayParameter     = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter   = apvts.getRawParameterValue (ParamIDs::damping);
    predelayParameter  = apvts.getRawParameterValue (ParamIDs::predelay);
    thresholdParameter = apvts.getRawParameterValue (ParamIDs::threshold);
    holdParameter      = apvts.getRawParameterValue (ParamIDs::hold);
    releaseParameter   = apvts.getRawParameterValue (ParamIDs::release);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstGatedReverbAudioProcessor::~MyFirstGatedReverbAudioProcessor() = default;

//==============================================================================
void MyFirstGatedReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto rateScale = sampleRate / 48000.0;
    const auto maximumCombLength = (int) std::ceil ((combBaseSamples.back() + rightSideOffset)
                                                    * rateScale) + 4;
    const auto maximumAllPassLength = (int) std::ceil ((allPassBaseSamples.back() + rightSideOffset)
                                                       * rateScale) + 4;

    combLines.prepare (numCombs, maximumCombLength);
    allPassLines.prepare (numAllPasses, maximumAllPassLength);
    predelayLines.prepare (2, (int) std::ceil (maximumPredelayMs * 0.001 * sampleRate) + 4);

    for (int side = 0; side < 2; ++side)
    {
        for (int comb = 0; comb < numCombsPerSide; ++comb)
        {
            const auto index = (size_t) (side * numCombsPerSide + comb);
            combDelays[index] = (float) ((combBaseSamples[(size_t) comb] + side * rightSideOffset)
                                         * rateScale);
        }

        for (int stage = 0; stage < numAllPassesPerSide; ++stage)
        {
            const auto index = (size_t) (side * numAllPassesPerSide + stage);
            allPassDelays[index] = (float) ((allPassBaseSamples[(size_t) stage] + side * rightSideOffset)
                                            * rateScale);
        }
    }

    combFeedback.fill (0.0f);
    dampingState.fill (0.0f);

    detectorEnvelope = 0.0f;
    gateGain = 0.0f;
    holdSamplesRemaining = 0;

    const auto dcCoefficients = waives::dsp::highPass (sampleRate, dcBlockerHz, 0.707);
    dcBlockerLeft.setCoefficients (dcCoefficients);
    dcBlockerRight.setCoefficients (dcCoefficients);
    dcBlockerLeft.reset();
    dcBlockerRight.reset();

    constexpr double rampSeconds = 0.02;

    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedPredelay.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedPredelay.setCurrentAndTargetValue (
        juce::jlimit (0.0f, (float) maximumPredelayMs, predelayParameter->load()));

    lastRetuneDecay = -1.0f;
    gateOpen.store (false, std::memory_order_relaxed);
}

void MyFirstGatedReverbAudioProcessor::releaseResources()
{
}

bool MyFirstGatedReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstGatedReverbAudioProcessor::retuneCombs (double sampleRate, float decaySeconds)
{
    for (int index = 0; index < numCombs; ++index)
    {
        // RT60: the gain that leaves 10^-3 of the energy after the decay time.
        const auto gain = std::pow (10.0, -3.0 * (double) combDelays[(size_t) index]
                                             / ((double) decaySeconds * sampleRate));
        combFeedback[(size_t) index] = juce::jmin (maximumFeedback, (float) gain);
    }
}

//==============================================================================
void MyFirstGatedReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstGatedReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstGatedReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedMix.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedPredelay.setTargetValue (
        juce::jlimit (0.0f, (float) maximumPredelayMs, predelayParameter->load()));

    // Once the bypass fade has reached dry the network cannot be heard, so skip
    // it instead of running eight feedback lines for silence.
    if (bypassed && smoothedMix.getCurrentValue() <= 1.0e-6f)
        return;

    const auto decayTarget = juce::jlimit ((float) minimumDecaySeconds,
                                           (float) maximumDecaySeconds,
                                           decayParameter->load());

    if (std::abs (decayTarget - lastRetuneDecay) > 0.001f)
    {
        retuneCombs (sampleRate, decayTarget);
        lastRetuneDecay = decayTarget;
    }

    const auto dampingHz = juce::jlimit (400.0f, juce::jmin (14000.0f, (float) sampleRate * 0.45f),
                                         dampingParameter->load());
    const auto dampingCoefficient = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                                      * dampingHz / sampleRate);

    const auto thresholdLinear = juce::Decibels::decibelsToGain (thresholdParameter->load());
    const auto holdSamples = (int) std::round (holdParameter->load() * 0.001 * sampleRate);
    const auto releaseDecrement = 1.0f / juce::jmax (1.0f, (float) (releaseParameter->load()
                                                                    * 0.001 * sampleRate));
    const auto attackIncrement = 1.0f / juce::jmax (1.0f, (float) (gateAttackSeconds * sampleRate));
    const auto detectorRelease = (float) std::exp (-1.0 / (detectorReleaseSeconds * sampleRate));
    const auto predelayScale = (float) (0.001 * sampleRate);

    float peakGateGain = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float input = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            input += buffer.getSample (channel, sample);

        input /= (float) numChannels;

        // The gate listens to the dry input, the way a hardware gate keyed off
        // the console channel would: the reverb tail itself must not hold it open.
        detectorEnvelope = juce::jmax (std::abs (input), detectorEnvelope * detectorRelease);
        const auto triggered = detectorEnvelope > thresholdLinear;

        if (triggered)
            holdSamplesRemaining = holdSamples;
        else if (holdSamplesRemaining > 0)
            --holdSamplesRemaining;

        if (triggered || holdSamplesRemaining > 0)
            gateGain = juce::jmin (1.0f, gateGain + attackIncrement);
        else
            gateGain = juce::jmax (0.0f, gateGain - releaseDecrement);

        peakGateGain = juce::jmax (peakGateGain, gateGain);

        const auto predelaySamples = smoothedPredelay.getNextValue() * predelayScale;

        predelayLines.write (0, input);
        predelayLines.write (1, input);
        const auto predelayed = predelayLines.read (0, predelaySamples);
        predelayLines.advance();

        std::array<float, 2> combSum { 0.0f, 0.0f };

        for (int index = 0; index < numCombs; ++index)
        {
            const auto delayed = combLines.read (index, combDelays[(size_t) index]);

            auto& damped = dampingState[(size_t) index];
            damped = dampingCoefficient * damped + (1.0f - dampingCoefficient) * delayed;

            combLines.write (index, predelayed * inputGain
                                        + combFeedback[(size_t) index] * damped);

            combSum[(size_t) (index >= numCombsPerSide ? 1 : 0)] += delayed;
        }

        combLines.advance();

        auto wetLeft  = combSum[0] * combSumScale;
        auto wetRight = combSum[1] * combSumScale;

        for (int stage = 0; stage < numAllPassesPerSide; ++stage)
        {
            const auto leftChannel = stage;
            const auto leftDelayed = allPassLines.read (leftChannel,
                                                        allPassDelays[(size_t) leftChannel]);
            const auto leftOutput = leftDelayed - allPassCoefficient * wetLeft;
            allPassLines.write (leftChannel, wetLeft + allPassCoefficient * leftOutput);
            wetLeft = leftOutput;

            const auto rightChannel = numAllPassesPerSide + stage;
            const auto rightDelayed = allPassLines.read (rightChannel,
                                                         allPassDelays[(size_t) rightChannel]);
            const auto rightOutput = rightDelayed - allPassCoefficient * wetRight;
            allPassLines.write (rightChannel, wetRight + allPassCoefficient * rightOutput);
            wetRight = rightOutput;
        }

        allPassLines.advance();

        wetLeft  = dcBlockerLeft.processSample (wetLeft) * gateGain;
        wetRight = dcBlockerRight.processSample (wetRight) * gateGain;

        const auto wet = smoothedMix.getNextValue();

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = numChannels == 1 ? 0.5f * (wetLeft + wetRight)
                                                    : (channel == 0 ? wetLeft : wetRight);

            buffer.setSample (channel, sample, dry * (1.0f - wet) + wetSample * wet);
        }
    }

    gateOpen.store (peakGateGain > 0.5f, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGatedReverbAudioProcessor::createEditor()
{
    return new MyFirstGatedReverbAudioProcessorEditor (*this);
}

bool MyFirstGatedReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGatedReverbAudioProcessor::getName() const
{
    return "MyFirstGatedReverb";
}

bool MyFirstGatedReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGatedReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstGatedReverbAudioProcessor::isMidiEffect() const { return false; }

double MyFirstGatedReverbAudioProcessor::getTailLengthSeconds() const
{
    return maximumDecaySeconds + maximumPredelayMs * 0.001;
}

//==============================================================================
int MyFirstGatedReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGatedReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGatedReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGatedReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGatedReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGatedReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGatedReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGatedReverbAudioProcessor();
}
