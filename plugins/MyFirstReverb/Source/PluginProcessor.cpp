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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        // The unit is chosen after rounding, not before: 999.99 ms would print as
        // "1000.0 ms", which parses back as 1000 ms and prints as "1.00 s".
        const auto rounded = std::round (milliseconds * 10.0f) / 10.0f;

        if (rounded >= 1000.0f)
            return juce::String (rounded / 1000.0f, 2) + " s";

        return juce::String (rounded, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("s") && ! trimmed.containsIgnoreCase ("ms")
                   ? numeric * 1000.0f
                   : numeric;
    }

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

    // Line lengths at 48 kHz. The values are close to mutually prime so the
    // echoes spread out instead of piling onto the same period.
    constexpr std::array<int, 8> baseDelaySamples {
        1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617
    };

    constexpr double maximumSize = 1.5;
    constexpr double maximumPredelaySeconds = 0.2;
    constexpr double minimumDecaySeconds = 0.2;
    constexpr double maximumDecaySeconds = 20.0;
    constexpr float silenceFloorDb = -120.0f;

    // Keeps the recursion strictly decaying even at the longest decay and the
    // largest room, so rounding can never push it into self-oscillation.
    constexpr float maximumFeedback = 0.9995f;

    // An FDN builds up energy over the decay time, so the input is scaled down
    // to keep a continuous tone near unity at the default 100 % wet mix.
    constexpr float inputGain = 0.06f;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::predelay, versionHint }, "Pre-delay",
        makeLogRange (0.0f, 200.0f, 20.0f), 20.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (0.2f, 20.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        makeLogRange (200.0f, 18000.0f, 2000.0f), 6000.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::size, versionHint }, "Size",
        juce::NormalisableRange<float> { 50.0f, 150.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstReverbAudioProcessor::MyFirstReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    predelayParameter = apvts.getRawParameterValue (ParamIDs::predelay);
    decayParameter    = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter  = apvts.getRawParameterValue (ParamIDs::damping);
    sizeParameter     = apvts.getRawParameterValue (ParamIDs::size);
    widthParameter    = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstReverbAudioProcessor::~MyFirstReverbAudioProcessor() = default;

//==============================================================================
void MyFirstReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto maximumDelay = (int) std::ceil (baseDelaySamples.back() * maximumSize
                                               * sampleRate / 48000.0);

    predelayLine.prepare (1, (int) std::ceil (maximumPredelaySeconds * sampleRate) + 4);
    fdnLines.prepare (numLines, maximumDelay + 4);

    dampingState.fill (0.0f);
    wetLevelPeakDb.store (silenceFloorDb, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedSize.reset (sampleRate, rampSeconds);
    smoothedDecay.reset (sampleRate, rampSeconds);
    smoothedPredelay.reset (sampleRate, rampSeconds);
    smoothedDampingCoefficient.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    const auto size = juce::jlimit (0.5f, (float) maximumSize, sizeParameter->load() * 0.01f);
    const auto decaySeconds = juce::jlimit ((float) minimumDecaySeconds,
                                            (float) maximumDecaySeconds,
                                            decayParameter->load());
    const auto predelaySamples = juce::jlimit (1.0f,
                                               (float) predelayLine.getCapacity() - 2.0f,
                                               predelayParameter->load() * 0.001f * (float) sampleRate);
    const auto dampingHz = juce::jlimit (200.0f, juce::jmin (18000.0f, (float) sampleRate * 0.45f),
                                         dampingParameter->load());

    smoothedSize.setCurrentAndTargetValue (size);
    smoothedDecay.setCurrentAndTargetValue (decaySeconds);
    smoothedPredelay.setCurrentAndTargetValue (predelaySamples);
    smoothedDampingCoefficient.setCurrentAndTargetValue (
        (float) std::exp (-2.0 * juce::MathConstants<double>::pi * dampingHz / sampleRate));

    lastRetuneSize = -1.0f;
    lastRetuneDecay = -1.0f;
}

void MyFirstReverbAudioProcessor::releaseResources()
{
}

bool MyFirstReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstReverbAudioProcessor::retune (double sampleRate, float size, float decaySeconds)
{
    const auto scale = (float) (size * sampleRate / 48000.0);
    const auto capacity = (float) fdnLines.getCapacity();

    for (int line = 0; line < numLines; ++line)
    {
        lineLengths[(size_t) line] = juce::jlimit (2.0f, capacity - 2.0f,
                                                   (float) baseDelaySamples[(size_t) line] * scale);

        // RT60: the gain that leaves 10^-3 of the energy after the decay time.
        const auto gain = std::pow (10.0, -3.0 * (double) lineLengths[(size_t) line]
                                              / ((double) decaySeconds * sampleRate));
        feedbackGains[(size_t) line] = juce::jmin (maximumFeedback, (float) gain);
    }
}

//==============================================================================
void MyFirstReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                        juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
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
    const auto sizeTarget = juce::jlimit (0.5f, (float) maximumSize, sizeParameter->load() * 0.01f);
    const auto width = juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f);
    const auto predelayTarget = juce::jlimit (1.0f,
                                              (float) predelayLine.getCapacity() - 2.0f,
                                              predelayParameter->load() * 0.001f * (float) sampleRate);

    const auto dampingHz = juce::jlimit (200.0f, juce::jmin (18000.0f, (float) sampleRate * 0.45f),
                                         dampingParameter->load());
    const auto dampingTarget = (float) std::exp (-2.0 * juce::MathConstants<double>::pi
                                                 * dampingHz / sampleRate);

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedSize.setTargetValue (sizeTarget);
    smoothedDecay.setTargetValue (decayTarget);
    smoothedPredelay.setTargetValue (predelayTarget);
    smoothedDampingCoefficient.setTargetValue (dampingTarget);

    // Once the bypass fade has reached dry the network cannot be heard, so skip
    // it entirely instead of running eight feedback lines for silence.
    if (bypassed && smoothedWet.getCurrentValue() <= 1.0e-6f)
        return;

    // Gains only depend on SIZE and DECAY; rebuilding them every block when
    // neither has moved is wasted work.
    const auto retuneSize  = smoothedSize.getCurrentValue();
    const auto retuneDecay = smoothedDecay.getCurrentValue();

    if (std::abs (retuneSize - lastRetuneSize) > 0.001f
        || std::abs (retuneDecay - lastRetuneDecay) > 0.001f)
    {
        retune (sampleRate, retuneSize, retuneDecay);
        lastRetuneSize  = retuneSize;
        lastRetuneDecay = retuneDecay;
    }

    const auto householderScale = 2.0f / (float) numLines;
    const auto lengthScale = (float) sampleRate / 48000.0f;
    float wetPeak = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        float input = 0.0f;

        for (int channel = 0; channel < numChannels; ++channel)
            input += buffer.getSample (channel, sample);

        input /= (float) numChannels;

        // Pre-delay runs on the dry sum, so both sides feed the network with
        // the same timing.
        predelayLine.write (0, input);
        const auto delayed = predelayLine.read (0, smoothedPredelay.getNextValue());
        predelayLine.advance();

        const auto dampingCoefficient = smoothedDampingCoefficient.getNextValue();
        const auto lineScale = smoothedSize.getNextValue() * lengthScale;

        float damped[numLines];
        float sum = 0.0f;

        for (int line = 0; line < numLines; ++line)
        {
            const auto length = (float) baseDelaySamples[(size_t) line] * lineScale;
            const auto value = fdnLines.read (line, length);
            auto& state = dampingState[(size_t) line];
            state = dampingCoefficient * state + (1.0f - dampingCoefficient) * value;
            damped[line] = state;
            sum += state;
        }

        // Householder feedback matrix: y = x - (2/N) * sum(x). It is
        // orthogonal, so it mixes the lines without changing their energy.
        for (int line = 0; line < numLines; ++line)
        {
            const auto reflected = damped[line] - householderScale * sum;
            fdnLines.write (line, inputGain * delayed
                                      + feedbackGains[(size_t) line] * reflected);
        }

        fdnLines.advance();

        // Odd and even lines carry different sums, which makes the two sides
        // decorrelated without a second network.
        auto wetLeft  = 0.5f * (damped[0] + damped[2] + damped[4] + damped[6]);
        auto wetRight = 0.5f * (damped[1] + damped[3] + damped[5] + damped[7]);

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

float MyFirstReverbAudioProcessor::getWetLevelDb() const noexcept
{
    return wetLevelPeakDb.exchange (silenceFloorDb, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstReverbAudioProcessor::createEditor()
{
    return new MyFirstReverbAudioProcessorEditor (*this);
}

bool MyFirstReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstReverbAudioProcessor::getName() const
{
    return "MyFirstReverb";
}

bool MyFirstReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstReverbAudioProcessor::isMidiEffect() const { return false; }
double MyFirstReverbAudioProcessor::getTailLengthSeconds() const { return maximumDecaySeconds; }

//==============================================================================
int MyFirstReverbAudioProcessor::getNumPrograms() { return 1; }
int MyFirstReverbAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstReverbAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstReverbAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstReverbAudioProcessor();
}
