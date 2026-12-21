#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }

    juce::String formatHertz (float value, int)
    {
        return value >= 1000.0f ? juce::String (value / 1000.0f, 1) + " kHz"
                                : juce::String (value, 0) + " Hz";
    }

    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }

    // Clap-validator's param-conversions round-trips every parameter through its
    // display string, so each format needs a parser that accepts the same units.
    float parseValue (const juce::String& text)
    {
        const auto trimmed = text.trim();

        if (trimmed.endsWithIgnoreCase ("kHz"))
            return trimmed.dropLastCharacters (3).getFloatValue() * 1000.0f;

        if (trimmed.endsWithIgnoreCase ("Hz"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        if (trimmed.endsWithIgnoreCase ("dB"))
            return trimmed.dropLastCharacters (2).getFloatValue();

        return trimmed.getFloatValue();
    }

    constexpr double rampSeconds = 0.02;

    // One slow turn per 1.8 s for wow, about seven per second for flutter.
    constexpr double wowRateHz     = 0.55;
    constexpr double flutterRateHz = 7.3;

    // Full-scale depths. Wow moves the head by 2.5 ms, flutter by 0.35 ms and
    // the random drift by 0.4 ms; together they stay far inside the delay line.
    constexpr double wowDepthSeconds     = 0.0025;
    constexpr double flutterDepthSeconds = 0.00035;
    constexpr double driftDepthSeconds   = 0.0004;

    constexpr double hissCutoffHz   = 1200.0;
    constexpr double rumbleCutoffHz = 45.0;

    constexpr float hissFullScale   = 0.08f;
    constexpr float rumbleFullScale = 2.0f;
    constexpr float crackleFullScale = 0.8f;

    // Crackle density: at 100 % roughly 190 pops per second at 48 kHz.
    constexpr float crackleProbability = 0.004f;

    constexpr int coefficientUpdateInterval = 32;
    constexpr int driftUpdateInterval = 2048;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstVinylAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::wow, versionHint }, "Wow",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::flutter, versionHint }, "Flutter",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crackle, versionHint }, "Crackle",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::hiss, versionHint }, "Hiss",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 15.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rumble, versionHint }, "Rumble",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::tone, versionHint }, "Tone",
        juce::NormalisableRange<float> { 1000.0f, 20000.0f, 1.0f, 0.25f }, 18000.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::output, versionHint }, "Output",
        juce::NormalisableRange<float> { -18.0f, 18.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::mix, versionHint }, "Mix",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)
            .withValueFromStringFunction (parseValue)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstVinylAudioProcessor::MyFirstVinylAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    wowParameter     = apvts.getRawParameterValue (ParamIDs::wow);
    flutterParameter = apvts.getRawParameterValue (ParamIDs::flutter);
    crackleParameter = apvts.getRawParameterValue (ParamIDs::crackle);
    hissParameter    = apvts.getRawParameterValue (ParamIDs::hiss);
    rumbleParameter  = apvts.getRawParameterValue (ParamIDs::rumble);
    toneParameter    = apvts.getRawParameterValue (ParamIDs::tone);
    outputParameter  = apvts.getRawParameterValue (ParamIDs::output);
    mixParameter     = apvts.getRawParameterValue (ParamIDs::mix);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstVinylAudioProcessor::~MyFirstVinylAudioProcessor() = default;

//==============================================================================
void MyFirstVinylAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedWow.reset (sampleRate, rampSeconds);
    smoothedFlutter.reset (sampleRate, rampSeconds);
    smoothedCrackle.reset (sampleRate, rampSeconds);
    smoothedHiss.reset (sampleRate, rampSeconds);
    smoothedRumble.reset (sampleRate, rampSeconds);
    smoothedTone.reset (sampleRate, rampSeconds);
    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);

    smoothedWow.setCurrentAndTargetValue (wowParameter->load() * 0.01f);
    smoothedFlutter.setCurrentAndTargetValue (flutterParameter->load() * 0.01f);
    smoothedCrackle.setCurrentAndTargetValue (crackleParameter->load() * 0.01f);
    smoothedHiss.setCurrentAndTargetValue (hissParameter->load() * 0.01f);
    smoothedRumble.setCurrentAndTargetValue (rumbleParameter->load() * 0.01f);
    smoothedTone.setCurrentAndTargetValue (toneParameter->load());
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);

    // Enough for the largest modulation excursion plus the interpolation guard.
    delayLine.prepare (2, (int) std::ceil (sampleRate * 0.05) + 8);

    hissCoefficients = waives::dsp::highPass (sampleRate, hissCutoffHz, 0.707);

    const auto toneCoefficients = waives::dsp::lowPass (sampleRate,
                                                        smoothedTone.getCurrentValue(), 0.707);

    for (auto& filter : hissFilters)
    {
        filter.reset();
        filter.setCoefficients (hissCoefficients);
    }

    for (auto& filter : toneFilters)
    {
        filter.reset();
        filter.setCoefficients (toneCoefficients);
    }

    hissNoise[0].seed (0x1234567u);
    hissNoise[1].seed (0x89abcdefu);
    crackleNoise[0].seed (0x0badf00du);
    crackleNoise[1].seed (0x0ddba11u);
    rumbleNoise.seed (0x5eed1234u);
    driftNoise.seed (0xfeedfaceu);

    wowIncrement = wowRateHz / sampleRate;
    flutterIncrement = flutterRateHz / sampleRate;

    rumbleCoefficient = (float) (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi
                                                 * rumbleCutoffHz / sampleRate));

    resetPlaybackState();
}

void MyFirstVinylAudioProcessor::resetPlaybackState() noexcept
{
    delayLine.reset();
    for (auto& filter : toneFilters)
        filter.reset();
    for (auto& filter : hissFilters)
        filter.reset();

    crackleValue = { 0.0f, 0.0f };
    crackleDecay = { 0.0f, 0.0f };
    crackleRemaining = { 0, 0 };
    rumbleState = { 0.0f, 0.0f };

    wowPhase = 0.0;
    flutterPhase = 0.0;
    drift = 0.0f;
    driftTarget = 0.0f;
    driftCounter = 0;
    coefficientCounter = 0;
}

void MyFirstVinylAudioProcessor::releaseResources()
{
}

bool MyFirstVinylAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstVinylAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstVinylAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstVinylAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                  bool forceBypass)
{
    juce::ScopedNoDenormals noDenormals;

    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), 2);
    const auto sampleRate  = currentSampleRate.load (std::memory_order_relaxed);

    if (numSamples <= 0 || numChannels <= 0 || sampleRate <= 0.0)
        return;

    smoothedWow.setTargetValue (wowParameter->load() * 0.01f);
    smoothedFlutter.setTargetValue (flutterParameter->load() * 0.01f);
    smoothedCrackle.setTargetValue (crackleParameter->load() * 0.01f);
    smoothedHiss.setTargetValue (hissParameter->load() * 0.01f);
    smoothedRumble.setTargetValue (rumbleParameter->load() * 0.01f);
    smoothedTone.setTargetValue (toneParameter->load());
    smoothedOutputGain.setTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : mixParameter->load() * 0.01f);

    const auto twoPi = juce::MathConstants<double>::twoPi;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wow        = smoothedWow.getNextValue();
        const auto flutter    = smoothedFlutter.getNextValue();
        const auto crackle    = smoothedCrackle.getNextValue();
        const auto hiss       = smoothedHiss.getNextValue();
        const auto rumble     = smoothedRumble.getNextValue();
        const auto tone       = smoothedTone.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto wetMix     = smoothedWet.getNextValue();

        if (++coefficientCounter >= coefficientUpdateInterval)
        {
            coefficientCounter = 0;

            const auto coefficients = waives::dsp::lowPass (sampleRate, tone, 0.707);

            for (auto& filter : toneFilters)
                filter.setCoefficients (coefficients);
        }

        wowPhase += wowIncrement;

        if (wowPhase >= 1.0)
            wowPhase -= 1.0;

        flutterPhase += flutterIncrement;

        if (flutterPhase >= 1.0)
            flutterPhase -= 1.0;

        if (--driftCounter <= 0)
        {
            driftCounter = driftUpdateInterval;
            driftTarget = driftNoise.next();
        }

        drift += 0.0005f * (driftTarget - drift);

        const auto modulation = (float) (wowDepthSeconds * (double) wow)
                                    * (float) std::sin (twoPi * wowPhase)
                                + (float) (flutterDepthSeconds * (double) flutter)
                                    * (float) std::sin (twoPi * flutterPhase)
                                + (float) (driftDepthSeconds * (double) wow) * drift;

        // A worn record only ever runs late, never ahead of the platter, so the
        // modulation only adds delay on top of the one-sample interpolation guard.
        const auto delaySamples = 1.0f + juce::jmax (0.0f, modulation) * (float) sampleRate;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto index = (size_t) channel;
            const auto dry   = buffer.getSample (channel, sample);

            delayLine.write (channel, dry);

            const auto delayed = delayLine.read (channel, delaySamples);

            const auto hissSample = hissFilters[index].processSample (hissNoise[index].next())
                                    * hiss * hissFullScale;

            rumbleState[index] += rumbleCoefficient
                                  * (rumbleNoise.next() - rumbleState[index]);
            const auto rumbleSample = rumbleState[index] * rumble * rumbleFullScale;

            auto crackleSample = 0.0f;

            if (crackleRemaining[index] > 0)
            {
                crackleSample = crackleValue[index];
                crackleValue[index] *= crackleDecay[index];
                --crackleRemaining[index];
            }
            else if (std::abs (crackleNoise[index].next()) < crackle * crackleProbability)
            {
                const auto amplitudeDraw = crackleNoise[index].next();
                const auto lengthDraw    = crackleNoise[index].next();
                const auto amplitude     = (0.15f + 0.85f * std::abs (amplitudeDraw))
                                           * crackle * crackleFullScale;
                const auto length        = 8 + (int) (std::abs (lengthDraw) * 40.0f);

                crackleValue[index]     = amplitudeDraw < 0.0f ? -amplitude : amplitude;
                crackleDecay[index]     = std::exp (-6.0f / (float) length);
                crackleRemaining[index] = length;
            }

            auto wet = delayed + hissSample + rumbleSample + crackleSample;
            wet = toneFilters[index].processSample (wet) * outputGain;

            buffer.setSample (channel, sample, dry + (wet - dry) * wetMix);
        }

        delayLine.advance();
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstVinylAudioProcessor::createEditor()
{
    return new MyFirstVinylAudioProcessorEditor (*this);
}

bool MyFirstVinylAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstVinylAudioProcessor::getName() const
{
    return "MyFirstVinyl";
}

bool MyFirstVinylAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstVinylAudioProcessor::producesMidi() const { return false; }
bool MyFirstVinylAudioProcessor::isMidiEffect() const { return false; }
double MyFirstVinylAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstVinylAudioProcessor::getNumPrograms() { return 1; }
int MyFirstVinylAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstVinylAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstVinylAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstVinylAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstVinylAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstVinylAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstVinylAudioProcessor();
}
