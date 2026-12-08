#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatVowel (float position, int)
    {
        static const char* const names[] = { "A", "E", "I", "O", "U" };

        const auto clamped  = juce::jlimit (0.0f, 4.0f, position);
        const auto lower    = (int) std::floor (clamped);
        const auto upper    = juce::jmin (lower + 1, 4);
        const auto fraction = clamped - (float) lower;

        if (fraction < 0.005f || lower == upper)
            return names[lower];

        // Keep the blend below 100 % so the text stays distinct from the
        // next vowel and round-trips through parseVowel().
        const auto percent = juce::jlimit (0, 99, juce::roundToInt (fraction * 100.0f));

        return juce::String (names[lower]) + ">" + names[upper] + " "
               + juce::String (percent) + "%";
    }

    float parseVowel (const juce::String& text)
    {
        static const char* const names[] = { "A", "E", "I", "O", "U" };

        const auto trimmed = text.trim();
        const auto upper   = trimmed.toUpperCase();

        int lower = -1;

        for (int i = 0; i < 5; ++i)
            if (upper.startsWith (names[i]))
            {
                lower = i;
                break;
            }

        if (lower < 0)
            return trimmed.getFloatValue();

        const auto arrow = upper.indexOfChar ('>');

        if (arrow >= 0)
        {
            const auto after = upper.substring (arrow + 1);
            const auto percent = juce::jlimit (0, 100,
                                               after.upToFirstOccurrenceOf ("%", false, false)
                                                   .getTrailingIntValue());

            if (after.substring (0, 1) == names[juce::jmin (lower + 1, 4)])
                return (float) lower + (float) percent / 100.0f;
        }

        return (float) lower;
    }

    juce::String formatPercent (float value, int) { return juce::String (value, 0) + " %"; }
    juce::String formatDecibels (float value, int) { return juce::String (value, 1) + " dB"; }

    // Retuning costs a handful of trig calls per band, so it runs at this
    // interval instead of every sample; 32 samples at 48 kHz is under a
    // millisecond.
    constexpr int retuneInterval = 32;

    constexpr double smoothingSeconds = 0.02;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstFormantFilterAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::vowel, versionHint }, "Vowel",
        juce::NormalisableRange<float> { 0.0f, 4.0f, 0.01f }, 0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction (formatVowel)
            .withValueFromStringFunction (parseVowel)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::shift, versionHint }, "Shift",
        juce::NormalisableRange<float> { 50.0f, 200.0f, 1.0f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::resonance, versionHint }, "Resonance",
        juce::NormalisableRange<float> { 50.0f, 300.0f, 1.0f }, 100.0f,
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

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstFormantFilterAudioProcessor::MyFirstFormantFilterAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    vowelParameter     = apvts.getRawParameterValue (ParamIDs::vowel);
    shiftParameter     = apvts.getRawParameterValue (ParamIDs::shift);
    resonanceParameter = apvts.getRawParameterValue (ParamIDs::resonance);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstFormantFilterAudioProcessor::~MyFirstFormantFilterAudioProcessor() = default;

//==============================================================================
void MyFirstFormantFilterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    smoothedVowel.reset (sampleRate, smoothingSeconds);
    smoothedShift.reset (sampleRate, smoothingSeconds);
    smoothedResonance.reset (sampleRate, smoothingSeconds);
    smoothedMix.reset (sampleRate, smoothingSeconds);
    smoothedOutputGain.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedVowel.setCurrentAndTargetValue (vowelParameter->load());
    smoothedShift.setCurrentAndTargetValue (shiftParameter->load() * 0.01f);
    smoothedResonance.setCurrentAndTargetValue (resonanceParameter->load() * 0.01f);
    smoothedMix.setCurrentAndTargetValue (mixParameter->load() * 0.01f);
    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    formants.prepare (sampleRate);
    formants.setParameters (vowelParameter->load(),
                            shiftParameter->load() * 0.01f,
                            resonanceParameter->load() * 0.01f);
}

void MyFirstFormantFilterAudioProcessor::releaseResources()
{
}

bool MyFirstFormantFilterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstFormantFilterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                       juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstFormantFilterAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                               juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstFormantFilterAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                          bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), waives::formant::maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    if (currentSampleRate.load (std::memory_order_relaxed) <= 0.0)
        return;

    smoothedVowel.setTargetValue (vowelParameter->load());
    smoothedShift.setTargetValue (shiftParameter->load() * 0.01f);
    smoothedResonance.setTargetValue (resonanceParameter->load() * 0.01f);
    smoothedMix.setTargetValue (juce::jlimit (0.0f, 1.0f, mixParameter->load() * 0.01f));
    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto vowel     = smoothedVowel.getNextValue();
        const auto shift     = smoothedShift.getNextValue();
        const auto resonance = smoothedResonance.getNextValue();
        const auto mix       = smoothedMix.getNextValue();
        const auto wet       = smoothedWet.getNextValue();
        const auto gain      = smoothedOutputGain.getNextValue();

        if (sample % retuneInterval == 0)
            formants.setParameters (vowel, shift, resonance);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            const auto dry = buffer.getSample (channel, sample);
            const auto wetSample = formants.processSample (channel, dry) * gain;

            // Blending against the dry signal keeps mix = 0 exactly transparent
            // and makes mix = 100 the full formant bank.
            const auto mixed = dry + mix * (wetSample - dry);

            buffer.setSample (channel, sample, dry + wet * (mixed - dry));
        }
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstFormantFilterAudioProcessor::createEditor()
{
    return new MyFirstFormantFilterAudioProcessorEditor (*this);
}

bool MyFirstFormantFilterAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstFormantFilterAudioProcessor::getName() const
{
    return "MyFirstFormantFilter";
}

bool MyFirstFormantFilterAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstFormantFilterAudioProcessor::producesMidi() const { return false; }
bool MyFirstFormantFilterAudioProcessor::isMidiEffect() const { return false; }
double MyFirstFormantFilterAudioProcessor::getTailLengthSeconds() const { return 0.05; }

//==============================================================================
int MyFirstFormantFilterAudioProcessor::getNumPrograms() { return 1; }
int MyFirstFormantFilterAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstFormantFilterAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstFormantFilterAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstFormantFilterAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstFormantFilterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstFormantFilterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstFormantFilterAudioProcessor();
}
