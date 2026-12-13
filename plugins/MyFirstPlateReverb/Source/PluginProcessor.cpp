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

    juce::String formatMilliseconds (float milliseconds, int)
    {
        return juce::String (milliseconds, 1) + " ms";
    }

    float parseMilliseconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        // "ms" also ends in "s", so it has to be tested first.
        if (trimmed.containsIgnoreCase ("ms"))
            return numeric;

        return trimmed.containsIgnoreCase ("s") ? numeric * 1000.0f : numeric;
    }

    juce::String formatSeconds (float seconds, int)
    {
        return juce::String (seconds, 2) + " s";
    }

    float parseSeconds (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("ms") ? numeric * 0.001f : numeric;
    }

    juce::String formatHertz (float hertz, int)
    {
        if (hertz >= 999.5f)
            return juce::String (hertz, 0) + " Hz";

        return juce::String (hertz, 1) + " Hz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("khz") ? numeric * 1000.0f : numeric;
    }

    juce::String formatPercent (float percent, int) { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)     { return juce::String (db, 2) + " dB"; }

    // The Dattorro delay lengths are quoted at 29761 Hz; every other rate
    // scales them so the plate keeps the same size and density.
    constexpr double referenceSampleRate = 29761.0;
    constexpr int diffuserLengths[4] = { 142, 107, 379, 277 };
    constexpr float diffuserGains[4] = { 0.75f, 0.75f, 0.625f, 0.625f };

    constexpr int leftModulatedLength  = 4453;
    constexpr int leftAllpass1Length   = 672;
    constexpr int rightModulatedLength = 4217;
    constexpr int rightAllpass1Length  = 4453;
    constexpr int delay2Length         = 1800;
    constexpr int allpass2Length       = 908;

    constexpr double leftLfoRate  = 0.50;
    constexpr double rightLfoRate = 0.37;
    constexpr double maximumModulation = 16.0;
}

//==============================================================================
void MyFirstPlateReverbAudioProcessor::Allpass::prepare (int delaySamples, float coefficient)
{
    length = juce::jmax (1, delaySamples);
    gain = coefficient;
    line.prepare (1, length + 2);
    reset();
}

void MyFirstPlateReverbAudioProcessor::Allpass::reset() noexcept
{
    line.reset();
}

float MyFirstPlateReverbAudioProcessor::Allpass::process (float x) noexcept
{
    const auto delayed = line.read (0, (float) length);
    const auto y = delayed - gain * x;

    line.write (0, x + gain * y);
    line.advance();

    return y;
}

//==============================================================================
void MyFirstPlateReverbAudioProcessor::TankBranch::prepare (int newModulatedLength,
                                                            int allpass1Length,
                                                            float allpass1Gain,
                                                            int newDelay2Length,
                                                            int allpass2Length,
                                                            float allpass2Gain,
                                                            int maximumModulationSamples)
{
    modulatedLength = juce::jmax (1, newModulatedLength);
    modulatedDelay.prepare (1, modulatedLength + maximumModulationSamples + 4);

    allpass1.prepare (allpass1Length, allpass1Gain);

    delay2Length = juce::jmax (1, newDelay2Length);
    delay2.prepare (1, delay2Length + 2);

    allpass2.prepare (allpass2Length, allpass2Gain);
    reset();
}

void MyFirstPlateReverbAudioProcessor::TankBranch::reset() noexcept
{
    modulatedDelay.reset();
    allpass1.reset();
    delay2.reset();
    allpass2.reset();
    dampingState = 0.0f;
}

int MyFirstPlateReverbAudioProcessor::TankBranch::getLoopLength() const noexcept
{
    return modulatedLength + allpass1.getLength() + delay2Length + allpass2.getLength();
}

float MyFirstPlateReverbAudioProcessor::TankBranch::process (float x, float modulationOffset,
                                                             float dampingCoefficient,
                                                             float& d1, float& d2,
                                                             float& a1, float& a2) noexcept
{
    d1 = modulatedDelay.read (0, (float) modulatedLength + modulationOffset);
    modulatedDelay.write (0, x);
    modulatedDelay.advance();

    a1 = allpass1.process (d1);

    d2 = delay2.read (0, (float) delay2Length);
    delay2.write (0, a1);
    delay2.advance();

    dampingState += dampingCoefficient * (d2 - dampingState);
    a2 = allpass2.process (dampingState);

    return a2;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstPlateReverbAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::predelay, versionHint }, "Pre-delay",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")
            .withStringFromValueFunction (formatMilliseconds)
            .withValueFromStringFunction (parseMilliseconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::decay, versionHint }, "Decay",
        makeLogRange (0.2f, 12.0f, 2.5f), 2.5f,
        juce::AudioParameterFloatAttributes().withLabel ("s")
            .withStringFromValueFunction (formatSeconds)
            .withValueFromStringFunction (parseSeconds)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::damping, versionHint }, "Damping",
        makeLogRange (500.0f, 16000.0f, 4000.0f), 8000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::lowCut, versionHint }, "Low cut",
        makeLogRange (20.0f, 500.0f, 100.0f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mod, versionHint }, "Modulation",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 30.0f,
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

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -12.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstPlateReverbAudioProcessor::MyFirstPlateReverbAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    predelayParameter = apvts.getRawParameterValue (ParamIDs::predelay);
    decayParameter    = apvts.getRawParameterValue (ParamIDs::decay);
    dampingParameter  = apvts.getRawParameterValue (ParamIDs::damping);
    lowCutParameter   = apvts.getRawParameterValue (ParamIDs::lowCut);
    modParameter      = apvts.getRawParameterValue (ParamIDs::mod);
    widthParameter    = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter      = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter   = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter   = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstPlateReverbAudioProcessor::~MyFirstPlateReverbAudioProcessor() = default;

//==============================================================================
void MyFirstPlateReverbAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto scale = juce::jmax (0.01, sampleRate / referenceSampleRate);

    maximumModulationSamples = juce::jmax (1, (int) std::ceil (maximumModulation * scale));

    preDelayLine.prepare (1, (int) std::ceil (0.200 * sampleRate) + 8);

    for (int index = 0; index < 4; ++index)
        diffusers[index].prepare ((int) std::round (diffuserLengths[index] * scale),
                                  diffuserGains[index]);

    tankLeft.prepare ((int) std::round (leftModulatedLength * scale),
                      (int) std::round (leftAllpass1Length * scale), -0.5f,
                      (int) std::round (delay2Length * scale),
                      (int) std::round (allpass2Length * scale), 0.5f,
                      maximumModulationSamples);

    tankRight.prepare ((int) std::round (rightModulatedLength * scale),
                       (int) std::round (rightAllpass1Length * scale), -0.5f,
                       (int) std::round (delay2Length * scale),
                       (int) std::round (allpass2Length * scale), 0.5f,
                       maximumModulationSamples);

    totalLoopSamples = tankLeft.getLoopLength() + tankRight.getLoopLength();

    lowCutFilter.reset();
    dcPreviousInput = 0.0f;
    dcPreviousOutput = 0.0f;

    constexpr double rampSeconds = 0.02;

    smoothedMix.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWidth.reset (sampleRate, rampSeconds);
    smoothedPredelaySamples.reset (sampleRate, rampSeconds);
    smoothedModulation.reset (sampleRate, rampSeconds);
    smoothedDecayGain.reset (sampleRate, rampSeconds);
    smoothedDampingCoefficient.reset (sampleRate, rampSeconds);

    const auto bypassed = bypassParameter->load() > 0.5f;

    smoothedMix.setCurrentAndTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWidth.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f));
    smoothedPredelaySamples.setCurrentAndTargetValue (
        (float) (predelayParameter->load() * 0.001 * sampleRate));
    smoothedModulation.setCurrentAndTargetValue (
        juce::jlimit (0.0f, 1.0f, modParameter->load() * 0.01f));

    const auto rt60 = juce::jmax (0.2f, decayParameter->load());
    const auto decayGain = std::pow (10.0, -1.5 * (double) totalLoopSamples
                                               / ((double) rt60 * sampleRate));
    smoothedDecayGain.setCurrentAndTargetValue (
        (float) juce::jlimit (0.0, 0.9995, decayGain));

    const auto dampingCutoff = juce::jlimit (10.0, sampleRate * 0.49,
                                             (double) dampingParameter->load());
    smoothedDampingCoefficient.setCurrentAndTargetValue (
        (float) juce::jlimit (0.0, 1.0,
                              1.0 - std::exp (-juce::MathConstants<double>::twoPi
                                              * dampingCutoff / sampleRate)));

    lfoPhaseLeft = 0.0;
    lfoPhaseRight = 0.0;
    leftBranchOutput = 0.0f;
    rightBranchOutput = 0.0f;
}

void MyFirstPlateReverbAudioProcessor::releaseResources()
{
}

bool MyFirstPlateReverbAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstPlateReverbAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstPlateReverbAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                             juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstPlateReverbAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                        bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedMix.setTargetValue (wetTarget);
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f));
    smoothedPredelaySamples.setTargetValue (
        (float) (predelayParameter->load() * 0.001 * sampleRate));
    smoothedModulation.setTargetValue (juce::jlimit (0.0f, 1.0f, modParameter->load() * 0.01f));

    const auto rt60 = juce::jmax (0.2f, decayParameter->load());
    const auto decayGain = std::pow (10.0, -1.5 * (double) totalLoopSamples
                                               / ((double) rt60 * sampleRate));
    smoothedDecayGain.setTargetValue ((float) juce::jlimit (0.0, 0.9995, decayGain));

    const auto dampingCutoff = juce::jlimit (10.0, sampleRate * 0.49,
                                             (double) dampingParameter->load());
    smoothedDampingCoefficient.setTargetValue (
        (float) juce::jlimit (0.0, 1.0,
                              1.0 - std::exp (-juce::MathConstants<double>::twoPi
                                              * dampingCutoff / sampleRate)));

    lowCutFilter.setCoefficients (
        waives::dsp::highPass (sampleRate, (double) lowCutParameter->load(), 0.707));

    const auto modulationSpan = (float) maximumModulationSamples;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedMix.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto width = smoothedWidth.getNextValue();
        const auto preDelaySamples = smoothedPredelaySamples.getNextValue();
        const auto modulation = smoothedModulation.getNextValue();
        const auto branchDecay = smoothedDecayGain.getNextValue();
        const auto dampingCoefficient = smoothedDampingCoefficient.getNextValue();

        const auto dryMono = numChannels == 1
                                 ? buffer.getSample (0, sample)
                                 : 0.5f * (buffer.getSample (0, sample)
                                           + buffer.getSample (1, sample));

        const auto lowCut = lowCutFilter.processSample (dryMono);
        const auto dcBlocked = lowCut - dcPreviousInput + 0.995f * dcPreviousOutput;
        dcPreviousInput = lowCut;
        dcPreviousOutput = dcBlocked;

        auto diffused = preDelayLine.read (0, preDelaySamples);
        preDelayLine.write (0, dcBlocked);
        preDelayLine.advance();

        for (auto& diffuser : diffusers)
            diffused = diffuser.process (diffused);

        const auto modulationLeft = modulation * modulationSpan
                                    * (float) std::sin (juce::MathConstants<double>::twoPi
                                                        * lfoPhaseLeft);
        const auto modulationRight = modulation * modulationSpan
                                     * (float) std::sin (juce::MathConstants<double>::twoPi
                                                         * lfoPhaseRight);

        lfoPhaseLeft += leftLfoRate / sampleRate;

        if (lfoPhaseLeft >= 1.0)
            lfoPhaseLeft -= 1.0;

        lfoPhaseRight += rightLfoRate / sampleRate;

        if (lfoPhaseRight >= 1.0)
            lfoPhaseRight -= 1.0;

        // The diffusers feed the left tank; the tanks then cross-feed each
        // other. Sending the input to both would excite the right tank's long
        // allpass directly and put a floor under the shortest decay.
        const auto leftInput  = diffused + branchDecay * rightBranchOutput;
        const auto rightInput = branchDecay * leftBranchOutput;

        float d1Left, d2Left, a1Left, a2Left;
        float d1Right, d2Right, a1Right, a2Right;

        leftBranchOutput = tankLeft.process (leftInput, modulationLeft, dampingCoefficient,
                                             d1Left, d2Left, a1Left, a2Left);
        rightBranchOutput = tankRight.process (rightInput, modulationRight, dampingCoefficient,
                                               d1Right, d2Right, a1Right, a2Right);

        auto wetLeft  = 0.6f * (d1Left + d2Left - a1Left + a2Left);
        auto wetRight = 0.6f * (d1Right + d2Right - a1Right + a2Right);

        const auto mid  = 0.5f * (wetLeft + wetRight);
        const auto side = 0.5f * (wetLeft - wetRight) * width;

        wetLeft  = juce::jlimit (-4.0f, 4.0f, mid + side);
        wetRight = juce::jlimit (-4.0f, 4.0f, mid - side);

        if (numChannels == 1)
        {
            const auto dry = buffer.getSample (0, sample);
            const auto wetMono = 0.5f * (wetLeft + wetRight) * outputGain;

            buffer.setSample (0, sample, dry * (1.0f - wet) + wetMono * wet);
        }
        else
        {
            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto dry = buffer.getSample (channel, sample);
                const auto wetSample = (channel == 0 ? wetLeft : wetRight) * outputGain;

                buffer.setSample (channel, sample, dry * (1.0f - wet) + wetSample * wet);
            }
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstPlateReverbAudioProcessor::createEditor()
{
    return new MyFirstPlateReverbAudioProcessorEditor (*this);
}

bool MyFirstPlateReverbAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstPlateReverbAudioProcessor::getName() const
{
    return "MyFirstPlateReverb";
}

bool MyFirstPlateReverbAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstPlateReverbAudioProcessor::producesMidi() const { return false; }
bool MyFirstPlateReverbAudioProcessor::isMidiEffect() const { return false; }

double MyFirstPlateReverbAudioProcessor::getTailLengthSeconds() const
{
    return 12.0;
}

//==============================================================================
int MyFirstPlateReverbAudioProcessor::getNumPrograms()             { return 1; }
int MyFirstPlateReverbAudioProcessor::getCurrentProgram()           { return 0; }
void MyFirstPlateReverbAudioProcessor::setCurrentProgram (int)      {}
const juce::String MyFirstPlateReverbAudioProcessor::getProgramName (int) { return {}; }
void MyFirstPlateReverbAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstPlateReverbAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    copyXmlToBinary (*xml, destData);
}

void MyFirstPlateReverbAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstPlateReverbAudioProcessor();
}
