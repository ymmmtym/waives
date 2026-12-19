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

    juce::String formatDecibels (float decibels, int)
    {
        return juce::String (decibels, 1) + " dB";
    }

    float parseDecibels (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    // One unit for the whole range: switching to seconds at 1000 ms makes the
    // text change shape across a round trip.
    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (juce::roundToInt (milliseconds)) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" has to be tested first: every "20 ms" also ends in "s".
        return trimmed.containsIgnoreCase ("ms") ? numeric
                                                 : trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f
                                                                                   : numeric;
    }

    juce::String formatSeconds (float seconds, int)
    {
        return juce::String (seconds, 1) + " s";
    }

    float parseSeconds (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    // Below this the input is treated as silence instead of dividing by zero.
    constexpr double energyFloor = 1.0e-12;

    // How quickly the meter sums follow the signal. Short enough to see a
    // phrase, long enough that the needle does not flicker per block.
    constexpr double correlationWindowSeconds = 0.3;

    // 1/sqrt(2): the 45 degree rotation that puts mid on the vertical axis.
    constexpr float rotation = 0.70710678118f;

    // Time constant for the peak marker falling back to the current value once
    // the hold has expired.
    constexpr double peakFallSeconds = 0.35;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstGoniometerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::zoom, 1 }, "Zoom",
        juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseDecibels)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, 1 }, "Decay",
        makeLogRange (30.0f, 2000.0f, 300.0f), 400.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hold, 1 }, "Peak Hold",
        makeLogRange (0.0f, 10.0f, 2.0f), 2.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatSeconds)
            .withValueFromStringFunction (parseSeconds)));

    return layout;
}

MyFirstGoniometerAudioProcessor::MyFirstGoniometerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    zoomParameter  = apvts.getRawParameterValue (ParamIDs::zoom);
    decayParameter = apvts.getRawParameterValue (ParamIDs::decay);
    holdParameter  = apvts.getRawParameterValue (ParamIDs::hold);
}

MyFirstGoniometerAudioProcessor::~MyFirstGoniometerAudioProcessor() = default;

//==============================================================================
void MyFirstGoniometerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    sumLeft = 0.0;
    sumRight = 0.0;
    sumCross = 0.0;

    heldPeak = 0.0f;
    holdRemainingSamples = 0.0;

    correlation.store (0.0f, std::memory_order_relaxed);
    peakCorrelation.store (0.0f, std::memory_order_relaxed);
    stereoWidthPercent.store (0.0f, std::memory_order_relaxed);

    resetDisplayPoints();
}

void MyFirstGoniometerAudioProcessor::releaseResources()
{
}

void MyFirstGoniometerAudioProcessor::resetDisplayPoints() noexcept
{
    displayFifo.reset();
    displayPoints.fill ({ 0.0f, 0.0f });
}

bool MyFirstGoniometerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstGoniometerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    analyseBlock (buffer);
}

void MyFirstGoniometerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    juce::ScopedNoDenormals noDenormals;

    // A meter keeps reading while the host bypasses the plugin; the audio is
    // never modified either way.
    analyseBlock (buffer);
}

void MyFirstGoniometerAudioProcessor::analyseBlock (const juce::AudioBuffer<float>& buffer)
{
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // A mono source is its own right channel, so it reads as fully correlated.
    const auto* left  = buffer.getReadPointer (0);
    const auto* right = numChannels > 1 ? buffer.getReadPointer (1) : left;

    double blockLeft = 0.0;
    double blockRight = 0.0;
    double blockCross = 0.0;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto l = (double) left[sample];
        const auto r = (double) right[sample];

        blockLeft  += l * l;
        blockRight += r * r;
        blockCross += l * r;
    }

    const auto coefficient = std::exp (-(double) numSamples
                                       / (correlationWindowSeconds * sampleRate));

    sumLeft  = coefficient * sumLeft  + blockLeft;
    sumRight = coefficient * sumRight + blockRight;
    sumCross = coefficient * sumCross + blockCross;

    const auto crossEnergy = std::sqrt (sumLeft * sumRight);

    const auto normalised = crossEnergy > energyFloor
                                ? (float) juce::jlimit (-1.0, 1.0, sumCross / crossEnergy)
                                : 0.0f;

    const auto midEnergy  = std::sqrt (juce::jmax (0.0, (sumLeft + sumRight + 2.0 * sumCross) * 0.25));
    const auto sideEnergy = std::sqrt (juce::jmax (0.0, (sumLeft + sumRight - 2.0 * sumCross) * 0.25));
    const auto totalEnergy = midEnergy + sideEnergy;

    correlation.store (normalised, std::memory_order_relaxed);
    stereoWidthPercent.store (totalEnergy > energyFloor
                                  ? (float) juce::jlimit (0.0, 100.0, 100.0 * sideEnergy / totalEnergy)
                                  : 0.0f,
                              std::memory_order_relaxed);

    updatePeakHold (normalised, numSamples, sampleRate);

    // Rotate the input pairs into the scope's coordinates: mid on the vertical
    // axis, side on the horizontal one. The zoom is a display setting, so it is
    // applied by the editor and not stored here.
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    displayFifo.prepareToWrite (numSamples, start1, size1, start2, size2);

    const auto write = [this, left, right] (int offset, int count, int destination)
    {
        for (int i = 0; i < count; ++i)
        {
            const auto l = left[offset + i];
            const auto r = right[offset + i];

            displayPoints[(size_t) (destination + i)] = { (l - r) * rotation, (l + r) * rotation };
        }
    };

    write (0, size1, start1);

    if (size2 > 0)
        write (size1, size2, start2);

    // A block larger than the free space drops its tail; the editor pulls every
    // tick, so the scope stays current either way.
    displayFifo.finishedWrite (size1 + size2);
}

void MyFirstGoniometerAudioProcessor::updatePeakHold (float newCorrelation,
                                                     int numSamples,
                                                     double sampleRate) noexcept
{
    const auto magnitude = std::abs (newCorrelation);

    if (magnitude > std::abs (heldPeak))
    {
        heldPeak = newCorrelation;
        holdRemainingSamples = (double) juce::jmax (0.0f, holdParameter->load())
                               * sampleRate;
    }
    else
    {
        holdRemainingSamples -= (double) numSamples;
    }

    if (holdRemainingSamples <= 0.0)
    {
        const auto fall = 1.0 - std::exp (-(double) numSamples / (peakFallSeconds * sampleRate));
        heldPeak += (newCorrelation - heldPeak) * (float) juce::jlimit (0.0, 1.0, fall);
    }

    peakCorrelation.store (heldPeak, std::memory_order_relaxed);
}

float MyFirstGoniometerAudioProcessor::getCorrelation() const noexcept
{
    return correlation.load (std::memory_order_relaxed);
}

float MyFirstGoniometerAudioProcessor::getPeakCorrelation() const noexcept
{
    return peakCorrelation.load (std::memory_order_relaxed);
}

float MyFirstGoniometerAudioProcessor::getStereoWidthPercent() const noexcept
{
    return stereoWidthPercent.load (std::memory_order_relaxed);
}

int MyFirstGoniometerAudioProcessor::pullDisplayPoints (juce::Point<float>* dest, int maxPoints) noexcept
{
    if (dest == nullptr || maxPoints <= 0)
        return 0;

    // Discard the oldest points rather than showing a stale figure.
    const auto overflow = displayFifo.getNumReady() - maxPoints;

    if (overflow > 0)
    {
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        displayFifo.prepareToRead (overflow, start1, size1, start2, size2);
        displayFifo.finishedRead (size1 + size2);
    }

    const auto wanted = juce::jmin (displayFifo.getNumReady(), maxPoints);

    if (wanted <= 0)
        return 0;

    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    displayFifo.prepareToRead (wanted, start1, size1, start2, size2);

    int written = 0;

    for (int i = 0; i < size1; ++i)
        dest[written++] = displayPoints[(size_t) (start1 + i)];

    for (int i = 0; i < size2; ++i)
        dest[written++] = displayPoints[(size_t) (start2 + i)];

    displayFifo.finishedRead (size1 + size2);

    return written;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstGoniometerAudioProcessor::createEditor()
{
    return new MyFirstGoniometerAudioProcessorEditor (*this);
}

bool MyFirstGoniometerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstGoniometerAudioProcessor::getName() const
{
    return "MyFirstGoniometer";
}

bool MyFirstGoniometerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstGoniometerAudioProcessor::producesMidi() const { return false; }
bool MyFirstGoniometerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstGoniometerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstGoniometerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstGoniometerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstGoniometerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstGoniometerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstGoniometerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstGoniometerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstGoniometerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstGoniometerAudioProcessor();
}
