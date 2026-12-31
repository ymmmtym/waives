#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatMilliseconds (float ms, int)
    {
        return (ms > 0.0f ? "+" : "") + juce::String (ms, 2) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        return text.trim().getFloatValue();
    }

    // The delay line is retuned with a glide rather than a jump: a hard switch
    // would splice two different moments of the signal together.
    constexpr double delaySmoothingSeconds = 0.1;
    constexpr double polaritySmoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstAutoAlignerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::autoAlign, versionHint }, "Auto", true));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::trim, versionHint }, "Trim",
        juce::NormalisableRange<float> { -20.0f, 20.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::polarity, versionHint }, "Polarity",
        juce::StringArray { "Auto", "Normal", "Invert" }, polarityAuto));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstAutoAlignerAudioProcessor::MyFirstAutoAlignerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout()),
      spectrumLeft ((size_t) fftSize),
      spectrumRight ((size_t) fftSize)
{
    autoParameter     = apvts.getRawParameterValue (ParamIDs::autoAlign);
    trimParameter     = apvts.getRawParameterValue (ParamIDs::trim);
    polarityParameter = apvts.getRawParameterValue (ParamIDs::polarity);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstAutoAlignerAudioProcessor::~MyFirstAutoAlignerAudioProcessor() = default;

//==============================================================================
void MyFirstAutoAlignerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    ringLeft.fill (0.0f);
    ringRight.fill (0.0f);
    writeIndex = 0;
    samplesSinceMeasurement = 0;

    autoDelayLeft = 0.0f;
    autoDelayRight = 0.0f;
    detectedPolarity = 1.0f;
    detectedLagSamples.store (0.0f, std::memory_order_relaxed);
    detectedCorrelation.store (0.0f, std::memory_order_relaxed);

    const auto trimSamples = trimParameter->load() * 0.001f * (float) sampleRate;

    smoothedDelayLeft.reset (sampleRate, delaySmoothingSeconds);
    smoothedDelayRight.reset (sampleRate, delaySmoothingSeconds);
    smoothedPolarity.reset (sampleRate, polaritySmoothingSeconds);

    smoothedDelayLeft.setCurrentAndTargetValue (juce::jmax (0.0f, -trimSamples));
    smoothedDelayRight.setCurrentAndTargetValue (juce::jmax (0.0f, trimSamples));
    smoothedPolarity.setCurrentAndTargetValue (polarityParameter->load() > 1.5f ? -1.0f : 1.0f);
}

void MyFirstAutoAlignerAudioProcessor::releaseResources()
{
}

bool MyFirstAutoAlignerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstAutoAlignerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstAutoAlignerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

float MyFirstAutoAlignerAudioProcessor::readRing (const std::array<float, ringSize>& ring,
                                                  float delay) const noexcept
{
    auto position = (float) writeIndex - delay;

    while (position < 0.0f)
        position += (float) ringSize;

    const auto index = (int) position;
    const auto fraction = position - (float) index;
    const auto next = (index + 1) % ringSize;

    return ring[(size_t) index] + fraction * (ring[(size_t) next] - ring[(size_t) index]);
}

void MyFirstAutoAlignerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    // A mono stream has nothing to align against, so it is left untouched.
    if (numChannels < 2)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    const auto measureAutomatically = autoParameter->load() > 0.5f;
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);
    const auto trimSamples = trimParameter->load() * 0.001f * (float) sampleRate;

    // Auto off freezes the last measurement instead of undoing it, so the
    // alignment survives a take where the performer stops playing.
    auto targetLeft  = autoDelayLeft;
    auto targetRight = autoDelayRight + trimSamples;

    // Only positive delays exist in a ring buffer, so a negative right trim is
    // expressed as the matching delay on the left channel.
    if (targetRight < 0.0f)
    {
        targetLeft -= targetRight;
        targetRight = 0.0f;
    }

    const auto maxDelay = (float) (ringSize - 4);
    smoothedDelayLeft.setTargetValue (juce::jlimit (0.0f, maxDelay, targetLeft));
    smoothedDelayRight.setTargetValue (juce::jlimit (0.0f, maxDelay, targetRight));

    const auto polarityMode = (int) std::lround (polarityParameter->load());
    const auto targetPolarity = polarityMode == polarityInvert ? -1.0f
                              : polarityMode == polarityNormal ? 1.0f
                                                               : detectedPolarity;
    smoothedPolarity.setTargetValue (targetPolarity);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto left  = buffer.getSample (0, sample);
        const auto right = buffer.getSample (1, sample);

        // The ring keeps the raw input, so the measurement never sees the
        // correction it produced.
        ringLeft[(size_t) writeIndex]  = left;
        ringRight[(size_t) writeIndex] = right;

        const auto delayLeft  = smoothedDelayLeft.getNextValue();
        const auto delayRight = smoothedDelayRight.getNextValue();
        const auto polarity   = smoothedPolarity.getNextValue();

        if (! bypassed)
        {
            buffer.setSample (0, sample, readRing (ringLeft, delayLeft));
            buffer.setSample (1, sample, readRing (ringRight, delayRight) * polarity);
        }

        writeIndex = (writeIndex + 1) % ringSize;
        ++samplesSinceMeasurement;
    }

    if (measureAutomatically && samplesSinceMeasurement >= measurementInterval)
    {
        samplesSinceMeasurement = 0;
        measure();
    }
}

void MyFirstAutoAlignerAudioProcessor::measure()
{
    const auto windowAt = [this] (const std::array<float, ringSize>& ring, int index)
    {
        return ring[(size_t) ((writeIndex + ringSize - windowLength + index) % ringSize)];
    };

    float energyLeft = 0.0f;
    float energyRight = 0.0f;

    for (int i = 0; i < fftSize; ++i)
    {
        if (i < windowLength)
        {
            const auto left  = windowAt (ringLeft, i);
            const auto right = windowAt (ringRight, i);

            spectrumLeft[(size_t) i]  = { left, 0.0f };
            spectrumRight[(size_t) i] = { right, 0.0f };

            energyLeft  += left * left;
            energyRight += right * right;
        }
        else
        {
            spectrumLeft[(size_t) i]  = { 0.0f, 0.0f };
            spectrumRight[(size_t) i] = { 0.0f, 0.0f };
        }
    }

    const auto energyProduct = energyLeft * energyRight;

    if (energyProduct < 1.0e-9f)
        return;

    fft.perform (spectrumLeft.data(), false);
    fft.perform (spectrumRight.data(), false);

    for (int i = 0; i < fftSize; ++i)
        spectrumLeft[(size_t) i] = std::conj (spectrumLeft[(size_t) i]) * spectrumRight[(size_t) i];

    fft.perform (spectrumLeft.data(), true);

    // The inverse transform is the circular cross-correlation: index k holds
    // sum(left[i] * right[i + k]), so a right channel that arrives k samples
    // late peaks at k and an early one peaks at fftSize - k.
    int peakIndex = 0;
    float peakValue = 0.0f;

    for (int i = 0; i < fftSize; ++i)
    {
        const auto value = spectrumLeft[(size_t) i].real();

        if (std::abs (value) > std::abs (peakValue))
        {
            peakValue = value;
            peakIndex = i;
        }
    }

    const auto lagIndex = peakIndex >= windowLength ? peakIndex - fftSize : peakIndex;

    // Parabolic interpolation around the peak turns the integer bin offset into
    // a sub-sample one, so the correction does not snap from bin to bin. The
    // scale of the transform cancels in this ratio.
    const auto previous = std::abs (spectrumLeft[(size_t) ((peakIndex + fftSize - 1) % fftSize)].real());
    const auto current  = std::abs (peakValue);
    const auto next     = std::abs (spectrumLeft[(size_t) ((peakIndex + 1) % fftSize)].real());
    const auto denominator = previous - 2.0f * current + next;

    auto lag = (float) lagIndex;

    if (std::abs (denominator) > 1.0e-9f)
        lag += juce::jlimit (-0.5f, 0.5f, 0.5f * (previous - next) / denominator);

    // Under half a sample the pair is already aligned; snapping to zero keeps
    // the pass-through exact instead of interpolating on every block.
    if (std::abs (lag) < 0.5f)
        lag = 0.0f;

    // Correlate the overlapping part of the window directly. The inverse
    // transform carries an implementation-defined scale, and this value has to
    // be a real correlation coefficient.
    double dot = 0.0;

    for (int i = 0; i < windowLength; ++i)
    {
        const auto j = i + lagIndex;

        if (j < 0 || j >= windowLength)
            continue;

        dot += (double) windowAt (ringLeft, i) * (double) windowAt (ringRight, j);
    }

    const auto normalised = juce::jlimit (-1.0f, 1.0f,
                                          (float) (dot / std::sqrt ((double) energyProduct)));

    if (std::abs (normalised) < acceptanceThreshold)
        return;

    detectedLagSamples.store (lag, std::memory_order_relaxed);
    detectedCorrelation.store (normalised, std::memory_order_relaxed);

    if (lag >= 0.0f)
    {
        autoDelayLeft = lag;
        autoDelayRight = 0.0f;
    }
    else
    {
        autoDelayLeft = 0.0f;
        autoDelayRight = -lag;
    }

    detectedPolarity = dot < 0.0 ? -1.0f : 1.0f;
}

//==============================================================================
double MyFirstAutoAlignerAudioProcessor::getDetectedDelayMs() const noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return 0.0;

    return (double) detectedLagSamples.load (std::memory_order_relaxed) * 1000.0 / sampleRate;
}

float MyFirstAutoAlignerAudioProcessor::getCorrelation() const noexcept
{
    return detectedCorrelation.load (std::memory_order_relaxed);
}

double MyFirstAutoAlignerAudioProcessor::getSearchRangeMs() const noexcept
{
    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return 0.0;

    return (double) (windowLength - 1) * 1000.0 / sampleRate;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstAutoAlignerAudioProcessor::createEditor()
{
    return new MyFirstAutoAlignerAudioProcessorEditor (*this);
}

bool MyFirstAutoAlignerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstAutoAlignerAudioProcessor::getName() const
{
    return "MyFirstAutoAligner";
}

bool MyFirstAutoAlignerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstAutoAlignerAudioProcessor::producesMidi() const { return false; }
bool MyFirstAutoAlignerAudioProcessor::isMidiEffect() const { return false; }

double MyFirstAutoAlignerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstAutoAlignerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstAutoAlignerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstAutoAlignerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstAutoAlignerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstAutoAlignerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstAutoAlignerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstAutoAlignerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstAutoAlignerAudioProcessor();
}
