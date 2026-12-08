#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace
{
    // One beat is a quarter note, so a 1/N note lasts 4/N beats.
    constexpr std::array<double, 4> sliceBeatsTable { 1.0, 0.5, 0.25, 0.125 };
    constexpr std::array<int, 4> repeatCounts { 1, 2, 4, 8 };

    // The longest slice is a quarter note at 20 bpm (3 s); the margin keeps a
    // little history before it so a slice can always be captured.
    constexpr double maxSliceSeconds = 3.5;

    // Short enough to feel like a stutter, long enough to hide the edit.
    constexpr double engageFadeSeconds = 0.002;

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }

    float parseNumber (const juce::String& text) { return text.trim().getFloatValue(); }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstBeatRepeaterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        juce::StringArray { "1/4", "1/8", "1/16", "1/32" }, 2));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::repeats, versionHint }, "Repeats",
        juce::StringArray { "1", "2", "4", "8" }, 1));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::chance, versionHint }, "Chance",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 50.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseNumber)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstBeatRepeaterAudioProcessor::MyFirstBeatRepeaterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter    = apvts.getRawParameterValue (ParamIDs::rate);
    repeatsParameter = apvts.getRawParameterValue (ParamIDs::repeats);
    chanceParameter  = apvts.getRawParameterValue (ParamIDs::chance);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstBeatRepeaterAudioProcessor::~MyFirstBeatRepeaterAudioProcessor() = default;

//==============================================================================
void MyFirstBeatRepeaterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    maxSliceSize = juce::jmax (1, (int) std::ceil (maxSliceSeconds * sampleRate));
    historySize  = maxSliceSize + 1;

    historyLeft.assign ((size_t) historySize, 0.0f);
    historyRight.assign ((size_t) historySize, 0.0f);
    loopLeft.assign ((size_t) maxSliceSize, 0.0f);
    loopRight.assign ((size_t) maxSliceSize, 0.0f);

    fadeSamples = juce::jmax (1, (int) std::lround (engageFadeSeconds * sampleRate));
    wetStep = 1.0f / (float) fadeSamples;
    wetGain = 0.0f;

    resetLoopState();
    lastBpm = 120.0;
    gridPhase = 0.0;
    rngState = 0x9e3779b9u;

    currentWet.store (0.0f, std::memory_order_relaxed);
    engagedFlag.store (false, std::memory_order_relaxed);
}

void MyFirstBeatRepeaterAudioProcessor::releaseResources()
{
}

void MyFirstBeatRepeaterAudioProcessor::resetLoopState() noexcept
{
    writeIndex = 0;
    historyFill = 0;
    loopLength = 0;
    loopPosition = 0;
    samplesRemaining = 0;
    engaged = false;
}

float MyFirstBeatRepeaterAudioProcessor::nextRandom() noexcept
{
    // xorshift32: deterministic and allocation free, which is all the chance
    // parameter needs on the audio thread.
    auto x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState = x != 0 ? x : 0x9e3779b9u;

    return (float) (x >> 8) * (1.0f / 16777216.0f);
}

bool MyFirstBeatRepeaterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstBeatRepeaterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstBeatRepeaterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstBeatRepeaterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0 || historySize <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto mix = juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f);

    if (bypassed)
    {
        // The loop fades out through the normal target; once it is silent the
        // buffer is left untouched so a bypassed plugin is bit-exact.
        if (wetGain <= 0.0f)
        {
            engaged = false;
            samplesRemaining = 0;
            engagedFlag.store (false, std::memory_order_relaxed);
            currentWet.store (0.0f, std::memory_order_relaxed);
            return;
        }
    }

    const auto rateIndex = juce::jlimit (0, 3, (int) std::lround (rateParameter->load()));
    const auto repeats   = repeatCounts[(size_t) juce::jlimit (0, 3, (int) std::lround (repeatsParameter->load()))];
    const auto chance    = juce::jlimit (0.0f, 1.0f, chanceParameter->load() * 0.01f);
    const auto outputGain = juce::Decibels::decibelsToGain (outputParameter->load());
    const auto sliceBeats = sliceBeatsTable[(size_t) rateIndex];

    // Follow the host's timeline when it is running; otherwise free-run at the
    // last tempo we saw so the grid still moves in a stopped transport.
    auto bpm = lastBpm;
    auto transportAligned = false;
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
                transportAligned = position->getIsPlaying();
            }
        }
    }

    lastBpm = bpm;

    if (transportAligned)
        gridPhase = ppq - std::floor (ppq / sliceBeats) * sliceBeats;

    if (! (gridPhase >= 0.0) || gridPhase >= sliceBeats)
        gridPhase = 0.0;

    const auto beatsPerSample = bpm / (60.0 * sampleRate);
    const auto sliceLengthAt = [sampleRate, bpm] (double beats)
    {
        return juce::jlimit (1, (int) std::ceil (maxSliceSeconds * sampleRate),
                             (int) std::llround (beats * (60.0 / bpm) * sampleRate));
    };

    auto* historyL = historyLeft.data();
    auto* historyR = historyRight.data();
    auto* loopL = loopLeft.data();
    auto* loopR = loopRight.data();

    for (int sample = 0; sample < numSamples; ++sample)
    {
        gridPhase += beatsPerSample;
        auto onBoundary = false;

        if (gridPhase >= sliceBeats)
        {
            gridPhase -= sliceBeats;
            onBoundary = true;
        }

        if (onBoundary && ! engaged && mix > 0.0f)
        {
            const auto sliceLength = sliceLengthAt (sliceBeats);

            // historyFill counts what has been written since the last dry
            // spell, so a slice never contains stale audio from before bypass.
            if (historyFill >= sliceLength && chance > 0.0f && nextRandom() < chance)
            {
                auto start = writeIndex - sliceLength;

                if (start < 0)
                    start += historySize;

                const auto firstPart = juce::jmin (sliceLength, historySize - start);

                std::memcpy (loopL, historyL + start, (size_t) firstPart * sizeof (float));
                std::memcpy (loopR, historyR + start, (size_t) firstPart * sizeof (float));

                if (sliceLength > firstPart)
                {
                    const auto remainder = sliceLength - firstPart;

                    std::memcpy (loopL + firstPart, historyL, (size_t) remainder * sizeof (float));
                    std::memcpy (loopR + firstPart, historyR, (size_t) remainder * sizeof (float));
                }

                loopLength = sliceLength;
                loopPosition = 0;
                samplesRemaining = sliceLength * repeats;
                engaged = true;
            }
        }

        const auto dryLeft  = buffer.getSample (0, sample);
        const auto dryRight = numChannels > 1 ? buffer.getSample (1, sample) : dryLeft;

        // The dry input goes into the history before it is overwritten, so the
        // captured slice is exactly the audio that led up to this boundary.
        historyL[writeIndex] = dryLeft;
        historyR[writeIndex] = dryRight;

        if (++writeIndex >= historySize)
            writeIndex = 0;

        if (historyFill < maxSliceSize)
            ++historyFill;

        float loopedLeft = dryLeft;
        float loopedRight = dryRight;

        if (engaged)
        {
            loopedLeft  = loopL[loopPosition];
            loopedRight = loopR[loopPosition];

            if (++loopPosition >= loopLength)
                loopPosition = 0;

            if (--samplesRemaining <= 0)
                engaged = false;
        }

        // The release fade runs over the last fadeSamples of the loop, so the
        // loop is already silent when it stops instead of clicking.
        const auto target = (bypassed || mix <= 0.0f) ? 0.0f
                          : (engaged && samplesRemaining > fadeSamples) ? mix
                                                                       : 0.0f;

        wetGain += juce::jlimit (-wetStep, wetStep, target - wetGain);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = channel == 0 ? dryLeft : dryRight;
            const auto looped = channel == 0 ? loopedLeft : loopedRight;

            // Exact endpoints keep the 0 % mix and unity output bit-transparent.
            const auto blended = wetGain <= 0.0f ? dry
                               : wetGain >= 1.0f ? looped
                                                 : dry + wetGain * (looped - dry);

            buffer.setSample (channel, sample, blended * outputGain);
        }
    }

    currentWet.store (wetGain, std::memory_order_relaxed);
    engagedFlag.store (engaged, std::memory_order_relaxed);
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstBeatRepeaterAudioProcessor::createEditor()
{
    return new MyFirstBeatRepeaterAudioProcessorEditor (*this);
}

bool MyFirstBeatRepeaterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstBeatRepeaterAudioProcessor::getName() const
{
    return "MyFirstBeatRepeater";
}

bool MyFirstBeatRepeaterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstBeatRepeaterAudioProcessor::producesMidi() const { return false; }
bool MyFirstBeatRepeaterAudioProcessor::isMidiEffect() const { return false; }

// A loop can outlast the block that started it; eight quarter notes at the
// slowest supported tempo is the longest tail the plugin can produce.
double MyFirstBeatRepeaterAudioProcessor::getTailLengthSeconds() const { return 8.0; }

//==============================================================================
int MyFirstBeatRepeaterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstBeatRepeaterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstBeatRepeaterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstBeatRepeaterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstBeatRepeaterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstBeatRepeaterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstBeatRepeaterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstBeatRepeaterAudioProcessor();
}
