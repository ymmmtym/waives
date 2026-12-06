#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    // Hosts (and the CLAP validator) require value -> text -> value -> text to be
    // stable, so every parameter formats itself.
    juce::String formatHertz (float hertz, int)
    {
        const auto magnitude = std::abs (hertz);

        if (magnitude >= 1000.0f)
            return juce::String (hertz / 1000.0f, 2) + " kHz";

        return juce::String (hertz, 0) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    constexpr double twoPi = 6.283185307179586476925286766559;

    // Ideal Hilbert kernel (2 / (pi n) for odd n, zero elsewhere) under a
    // Blackman window. Antisymmetric, so the response is -j above DC: the
    // quadrature signal the shifter needs. Normalised at 1 kHz because the
    // window costs a few percent of gain.
    std::vector<float> designHilbertKernel()
    {
        std::vector<float> kernel ((size_t) MyFirstFrequencyShifterAudioProcessor::hilbertTaps, 0.0f);

        const auto centre = MyFirstFrequencyShifterAudioProcessor::hilbertTaps / 2;
        const auto last = (double) (MyFirstFrequencyShifterAudioProcessor::hilbertTaps - 1);

        for (int index = 0; index < MyFirstFrequencyShifterAudioProcessor::hilbertTaps; ++index)
        {
            const auto distance = index - centre;

            if (distance == 0 || distance % 2 == 0)
                continue;

            const auto position = (double) index;
            const auto window = 0.42 - 0.5 * std::cos (twoPi * position / last)
                                     + 0.08 * std::cos (2.0 * twoPi * position / last);

            kernel[(size_t) index] = (float) (2.0 / (juce::MathConstants<double>::pi * (double) distance)
                                              * window);
        }

        double real = 0.0;
        double imaginary = 0.0;

        for (int index = 0; index < MyFirstFrequencyShifterAudioProcessor::hilbertTaps; ++index)
        {
            const auto omega = twoPi * 1000.0 / 48000.0 * (double) index;
            real += (double) kernel[(size_t) index] * std::cos (omega);
            imaginary -= (double) kernel[(size_t) index] * std::sin (omega);
        }

        const auto magnitude = std::sqrt (real * real + imaginary * imaginary);

        if (magnitude > 0.0)
        {
            const auto scale = (float) (1.0 / magnitude);

            for (auto& tap : kernel)
                tap *= scale;
        }

        return kernel;
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFrequencyShifterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shift, versionHint }, "Shift",
        juce::NormalisableRange<float> { -2000.0f, 2000.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::offset, versionHint }, "Offset",
        juce::NormalisableRange<float> { -500.0f, 500.0f, 1.0f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatHertz (value, maxLength);
            })
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatPercent (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -24.0f, 24.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction ([] (float value, int maxLength)
            {
                return formatDecibels (value, maxLength);
            })));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFrequencyShifterAudioProcessor::MyFirstFrequencyShifterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    shiftParameter  = apvts.getRawParameterValue (ParamIDs::shift);
    offsetParameter = apvts.getRawParameterValue (ParamIDs::offset);
    mixParameter    = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFrequencyShifterAudioProcessor::~MyFirstFrequencyShifterAudioProcessor() = default;

//==============================================================================
void MyFirstFrequencyShifterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    constexpr double rampSeconds = 0.02;

    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);

    // A session saved with the bypass engaged starts silent, so the first block
    // does not ramp down from the shifted signal.
    const auto mixPercent = mixParameter->load();   // real value, 0..100
    const auto outputDb   = outputParameter->load(); // real value, -24..24 dB

    smoothedMix.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixPercent * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputDb));

    hilbertKernel = designHilbertKernel();

    const auto channels = juce::jlimit (1, 2, getTotalNumOutputChannels());

    history.assign ((size_t) channels * (size_t) hilbertTaps, 0.0f);
    historyIndex = 0;

    dryDelay.prepare (channels, latencySamples + 4);

    // DC and sub-bass have no useful quadrature partner: without this the
    // shifter turns a DC offset into a slow wobble.
    const auto highPass = waives::dsp::highPass (sampleRate, 20.0, 0.7071);

    for (auto& blocker : dcBlocker)
    {
        blocker.setCoefficients (highPass);
        blocker.reset();
    }

    phaseCos = { 1.0f, 1.0f };
    phaseSin = { 0.0f, 0.0f };
    renormCountdown = 512;

    currentShiftHz.store (shiftParameter->load(), std::memory_order_relaxed);

    setLatencySamples (latencySamples);
}

void MyFirstFrequencyShifterAudioProcessor::releaseResources()
{
}

bool MyFirstFrequencyShifterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFrequencyShifterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                          juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFrequencyShifterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                                  juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFrequencyShifterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                             bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0 || hilbertKernel.empty())
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;

    const auto mixPercent = mixParameter->load();    // real value, 0..100
    const auto outputDb   = outputParameter->load(); // real value, -24..24 dB

    smoothedMix.setTargetValue (bypassed ? 0.0f : mixPercent * 0.01f);
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputDb));

    const auto shiftHz = shiftParameter->load();
    const auto offsetHz = offsetParameter->load();

    currentShiftHz.store (shiftHz, std::memory_order_relaxed);

    const auto historyChannels = juce::jmax (1, (int) (history.size() / (size_t) hilbertTaps));
    const auto processedChannels = juce::jmin (numChannels, historyChannels);

    // The right channel can be detuned by OFFSET so a mono source turns into a
    // wide, slowly beating stereo pair.
    std::array<double, 2> stepCos { 1.0, 1.0 };
    std::array<double, 2> stepSin { 0.0, 0.0 };

    for (int channel = 0; channel < 2; ++channel)
    {
        const auto hertz = (double) shiftHz + (channel == 1 ? (double) offsetHz : 0.0);
        const auto angle = twoPi * hertz / sampleRate;

        stepCos[(size_t) channel] = std::cos (angle);
        stepSin[(size_t) channel] = std::sin (angle);
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto mix = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto dryMix = 1.0f - mix;

        for (int channel = 0; channel < processedChannels; ++channel)
        {
            const auto index = (size_t) channel;

            const auto input = buffer.getSample (channel, sample);
            dryDelay.write (channel, input);

            auto* channelHistory = history.data() + index * (size_t) hilbertTaps;
            channelHistory[historyIndex] = dcBlocker[index].processSample (input);

            auto inPhaseIndex = historyIndex - latencySamples;

            if (inPhaseIndex < 0)
                inPhaseIndex += hilbertTaps;

            const auto inPhase = channelHistory[inPhaseIndex];

            float quadrature = 0.0f;
            auto tapIndex = historyIndex;

            for (int tap = 0; tap < hilbertTaps; ++tap)
            {
                quadrature += hilbertKernel[(size_t) tap] * channelHistory[tapIndex];

                if (--tapIndex < 0)
                    tapIndex += hilbertTaps;
            }

            // A single sideband: the in-phase part against cos and the
            // quadrature part against -sin leave only the sum frequency.
            const auto wet = (inPhase * phaseCos[index] - quadrature * phaseSin[index]) * outputGain;
            const auto dry = dryDelay.read (channel, (float) latencySamples);

            buffer.setSample (channel, sample, dry * dryMix + wet * mix);

            const auto nextCos = (float) ((double) phaseCos[index] * stepCos[index]
                                          - (double) phaseSin[index] * stepSin[index]);
            const auto nextSin = (float) ((double) phaseSin[index] * stepCos[index]
                                          + (double) phaseCos[index] * stepSin[index]);

            phaseCos[index] = nextCos;
            phaseSin[index] = nextSin;
        }

        // The rotation is orthogonal, so float rounding is the only drift; a
        // periodic renormalisation keeps it from accumulating over a session.
        if (--renormCountdown <= 0)
        {
            for (size_t channel = 0; channel < 2; ++channel)
            {
                const auto magnitude = std::sqrt (phaseCos[channel] * phaseCos[channel]
                                                  + phaseSin[channel] * phaseSin[channel]);

                if (magnitude > 0.0f)
                {
                    phaseCos[channel] /= magnitude;
                    phaseSin[channel] /= magnitude;
                }
            }

            renormCountdown = 512;
        }

        if (++historyIndex >= hilbertTaps)
            historyIndex = 0;

        dryDelay.advance();
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFrequencyShifterAudioProcessor::createEditor()
{
    return new MyFirstFrequencyShifterAudioProcessorEditor (*this);
}

bool MyFirstFrequencyShifterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFrequencyShifterAudioProcessor::getName() const
{
    return "MyFirstFrequencyShifter";
}

bool MyFirstFrequencyShifterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFrequencyShifterAudioProcessor::producesMidi() const { return false; }
bool MyFirstFrequencyShifterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFrequencyShifterAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstFrequencyShifterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFrequencyShifterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFrequencyShifterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFrequencyShifterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFrequencyShifterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFrequencyShifterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFrequencyShifterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFrequencyShifterAudioProcessor();
}
