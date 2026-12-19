#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace
{
    juce::String formatPercent (float percent, int) { return juce::String (percent, 0) + " %"; }
    juce::String formatDecibels (float decibels, int) { return juce::String (decibels, 1) + " dB"; }

    constexpr double smoothingSeconds = 0.02;
    constexpr double profileFadeSeconds = 0.02;

    constexpr int versionHint = 1;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMixCheckerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    juce::StringArray profileNames;

    for (const auto& profile : waives::mixchecker::profiles)
        profileNames.add (profile.name);

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::profile, versionHint }, "Profile", profileNames, 0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 200.0f, 0.1f }, 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::mono, versionHint }, "Mono", false));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::invert, versionHint }, "Invert", false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::trim, versionHint }, "Trim",
        juce::NormalisableRange<float> { -24.0f, 12.0f, 0.1f }, 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")
            .withStringFromValueFunction (formatDecibels)));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, versionHint }, "Bypass", false));

    return layout;
}

MyFirstMixCheckerAudioProcessor::MyFirstMixCheckerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    profileParameter = apvts.getRawParameterValue (ParamIDs::profile);
    widthParameter   = apvts.getRawParameterValue (ParamIDs::width);
    monoParameter    = apvts.getRawParameterValue (ParamIDs::mono);
    invertParameter  = apvts.getRawParameterValue (ParamIDs::invert);
    trimParameter    = apvts.getRawParameterValue (ParamIDs::trim);
    bypassParameter  = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstMixCheckerAudioProcessor::~MyFirstMixCheckerAudioProcessor() = default;

//==============================================================================
void MyFirstMixCheckerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    currentSampleRate.store (sampleRate, std::memory_order_relaxed);

    smoothedWidth.reset (sampleRate, smoothingSeconds);
    smoothedMono.reset (sampleRate, smoothingSeconds);
    smoothedGain.reset (sampleRate, smoothingSeconds);
    smoothedWet.reset (sampleRate, smoothingSeconds);

    smoothedWidth.setCurrentAndTargetValue (widthParameter->load() * 0.01f);
    smoothedMono.setCurrentAndTargetValue (monoParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (trimParameter->load()));
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    currentProfile = waives::mixchecker::clampProfile (
        (int) std::lround (profileParameter->load()));

    for (auto& chain : chains)
    {
        chain.reset();
        waives::mixchecker::setProfile (chain, sampleRate, currentProfile);
    }

    for (auto& chain : previousChains)
        chain.reset();

    debugCounter = 0;

    profileFade = 1.0f;
    profileFadeStep = (float) (1.0 / (profileFadeSeconds * juce::jmax (1.0, sampleRate)));
}

void MyFirstMixCheckerAudioProcessor::releaseResources()
{
}

bool MyFirstMixCheckerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstMixCheckerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                    juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstMixCheckerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                            juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstMixCheckerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                       bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto profile = waives::mixchecker::clampProfile (
        (int) std::lround (profileParameter->load()));

    if (profile != currentProfile)
    {
        for (size_t channel = 0; channel < chains.size(); ++channel)
        {
            previousChains[channel].copyStateFrom (chains[channel]);
            waives::mixchecker::setProfile (chains[channel], sampleRate, profile);
        }

        currentProfile = profile;
        profileFade = 0.0f;
    }

    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 2.0f, widthParameter->load() * 0.01f));
    smoothedMono.setTargetValue (monoParameter->load() > 0.5f ? 1.0f : 0.0f);
    smoothedGain.setTargetValue (juce::Decibels::decibelsToGain (trimParameter->load()));

    const auto bypassed = forceBypass || bypassParameter->load() > 0.5f;
    smoothedWet.setTargetValue (bypassed ? 0.0f : 1.0f);

    const auto polarity = invertParameter->load() > 0.5f ? -1.0f : 1.0f;
    const auto isStereo = numChannels > 1;
    const auto fading = profileFade < 1.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto width = smoothedWidth.getNextValue();
        const auto mono = smoothedMono.getNextValue();
        const auto gain = smoothedGain.getNextValue() * polarity;
        const auto wet = smoothedWet.getNextValue();

        auto dryLeft  = buffer.getSample (0, sample);
        auto dryRight = isStereo ? buffer.getSample (1, sample) : dryLeft;

        auto left  = dryLeft;
        auto right = dryRight;

        if (isStereo)
        {
            if (std::abs (width - 1.0f) > 1.0e-7f)
            {
                const auto mid  = 0.5f * (left + right);
                const auto side = 0.5f * (left - right) * width;
                left  = mid + side;
                right = mid - side;
            }

            if (mono > 0.0f)
            {
                const auto mid = 0.5f * (left + right);
                left  += mono * (mid - left);
                right += mono * (mid - right);
            }
        }

        auto leftOut  = chains[0].processSample (left);

        if (debugCounter + sample == 14400 || debugCounter + sample == 24000)
        {
            const auto& c = chains[0].highPass.coefficients;
            std::fprintf (stderr, "DEBUG state %lld mono=%.8f width=%.8f gain=%.8f wet=%.8f profile=%d isStereo=%d dryL=%.8f dryR=%.8f in=%.8f out=%.8f hp={%.6f,%.6f,%.6f,%.6f,%.6f}\n",
                          debugCounter + sample, (double) mono, (double) width, (double) gain,
                          (double) wet, currentProfile, (int) isStereo, (double) dryLeft,
                          (double) dryRight, (double) left, (double) leftOut,
                          (double) c[0], (double) c[1], (double) c[2], (double) c[3], (double) c[4]);
        }
        auto rightOut = isStereo ? chains[1].processSample (right) : leftOut;

        if (fading)
        {
            const auto fade = profileFade;
            const auto previousLeft  = previousChains[0].processSample (left);
            const auto previousRight = isStereo ? previousChains[1].processSample (right)
                                                : previousLeft;

            leftOut  = previousLeft  + fade * (leftOut  - previousLeft);
            rightOut = previousRight + fade * (rightOut - previousRight);

            profileFade = juce::jmin (1.0f, profileFade + profileFadeStep);
        }

        leftOut  *= gain;
        rightOut *= gain;

        buffer.setSample (0, sample, wet * leftOut + (1.0f - wet) * dryLeft);

        if (isStereo)
            buffer.setSample (1, sample, wet * rightOut + (1.0f - wet) * dryRight);
    }

    debugCounter += numSamples;
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMixCheckerAudioProcessor::createEditor()
{
    return new MyFirstMixCheckerAudioProcessorEditor (*this);
}

bool MyFirstMixCheckerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstMixCheckerAudioProcessor::getName() const
{
    return "MyFirstMixChecker";
}

bool MyFirstMixCheckerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstMixCheckerAudioProcessor::producesMidi() const { return false; }
bool MyFirstMixCheckerAudioProcessor::isMidiEffect() const { return false; }
double MyFirstMixCheckerAudioProcessor::getTailLengthSeconds() const { return 0.0; }

//==============================================================================
int MyFirstMixCheckerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstMixCheckerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstMixCheckerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstMixCheckerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstMixCheckerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstMixCheckerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMixCheckerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMixCheckerAudioProcessor();
}
