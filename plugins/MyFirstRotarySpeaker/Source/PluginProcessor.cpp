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

    juce::String formatHertz (float hertz, int)
    {
        // Choose the unit from the value the text will actually show: a
        // displayed "999.5 mHz" parses back as 1 Hz and would switch units.
        const auto milliHertz = hertz * 1000.0f;
        const auto shownMilliHertz = std::round (milliHertz * 10.0f) / 10.0f;

        if (shownMilliHertz >= 999.5f)
            return juce::String (hertz, 2) + " Hz";

        auto text = juce::String (shownMilliHertz, 1);

        if (text.endsWith (".0"))
            text = text.dropLastCharacters (2);

        return text + " mHz";
    }

    float parseHertz (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("mhz") ? numeric * 0.001f : numeric;
    }

    juce::String formatCoarseHertz (float hertz, int) { return juce::String (juce::roundToInt (hertz)) + " Hz"; }
    juce::String formatPercent (float percent, int)   { return juce::String (percent, 1) + " %"; }
    juce::String formatDecibels (float db, int)       { return juce::String (db, 2) + " dB"; }

    // A real cabinet has a static delay between the rotor and the microphone.
    // Keeping it small leaves the Doppler swing room to move in both directions.
    constexpr double baseDelayMs = 1.5;

    // Peak-to-peak delay swing at 100 % Doppler. Three milliseconds at 6 Hz is
    // roughly 5 % pitch deviation, which is what makes the horn "sing".
    constexpr double maximumSwingMs = 3.0;

    constexpr double maximumDelayMs = baseDelayMs + maximumSwingMs + 1.0;

    // The bass rotor is larger and turns slower than the treble horn. A fixed
    // ratio keeps the two rotors from locking into one wobble.
    constexpr double drumRateRatio = 0.8;

    constexpr double pi = 3.14159265358979323846;

    // One rotor seen from one microphone. `position` is the rotor angle in
    // cycles; the microphone sits at 0, so the signal is loudest and the delay
    // shortest when the rotor faces it.
    inline float rotorAngle (double position) noexcept
    {
        return (float) (2.0 * pi * (position - std::floor (position)));
    }
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstRotarySpeakerAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    constexpr int versionHint = 1;

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::rate, versionHint }, "Rate",
        makeLogRange (0.1f, 10.0f, 1.0f), 1.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatHertz)
            .withValueFromStringFunction (parseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::depth, versionHint }, "Depth",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 70.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::doppler, versionHint }, "Doppler",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 60.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction (formatPercent)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::crossover, versionHint }, "Crossover",
        makeLogRange (200.0f, 2000.0f, 800.0f), 800.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")
            .withStringFromValueFunction (formatCoarseHertz)));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ParamIDs::width, versionHint }, "Width",
        juce::NormalisableRange<float> { 0.0f, 100.0f, 0.1f }, 70.0f,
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

MyFirstRotarySpeakerAudioProcessor::MyFirstRotarySpeakerAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    rateParameter      = apvts.getRawParameterValue (ParamIDs::rate);
    depthParameter     = apvts.getRawParameterValue (ParamIDs::depth);
    dopplerParameter   = apvts.getRawParameterValue (ParamIDs::doppler);
    crossoverParameter = apvts.getRawParameterValue (ParamIDs::crossover);
    widthParameter     = apvts.getRawParameterValue (ParamIDs::width);
    mixParameter       = apvts.getRawParameterValue (ParamIDs::mix);
    outputParameter    = apvts.getRawParameterValue (ParamIDs::output);
    bypassParameter    = apvts.getRawParameterValue (ParamIDs::bypass);
}

MyFirstRotarySpeakerAudioProcessor::~MyFirstRotarySpeakerAudioProcessor() = default;

//==============================================================================
void MyFirstRotarySpeakerAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);

    const auto channels = juce::jlimit (1, maxChannels, getTotalNumOutputChannels());
    const auto capacity = (int) std::ceil (maximumDelayMs * 0.001 * juce::jmax (1.0, sampleRate)) + 8;

    hornDelay.prepare (channels, capacity);
    drumDelay.prepare (channels, capacity);

    for (int channel = 0; channel < maxChannels; ++channel)
    {
        lowPassA[(size_t) channel].reset();
        lowPassB[(size_t) channel].reset();
    }

    constexpr double rampSeconds = 0.02;

    smoothedOutputGain.reset (sampleRate, rampSeconds);
    smoothedWet.reset (sampleRate, rampSeconds);
    smoothedRate.reset (sampleRate, rampSeconds);
    smoothedDepth.reset (sampleRate, rampSeconds);
    smoothedDoppler.reset (sampleRate, rampSeconds);
    smoothedWidth.reset (sampleRate, rampSeconds);

    smoothedOutputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (outputParameter->load()));
    // A session saved with the bypass engaged starts dry, so the first block
    // does not ramp down from a full wet mix.
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f
                                              ? 0.0f
                                              : mixParameter->load() * 0.01f);
    smoothedRate.setCurrentAndTargetValue (rateParameter->load());
    smoothedDepth.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f));
    smoothedDoppler.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, dopplerParameter->load() * 0.01f));
    smoothedWidth.setCurrentAndTargetValue (juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f));

    hornPhase = 0.0;
    drumPhase = 0.0;
}

void MyFirstRotarySpeakerAudioProcessor::releaseResources()
{
}

bool MyFirstRotarySpeakerAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& input  = layouts.getMainInputChannelSet();
    const auto& output = layouts.getMainOutputChannelSet();

    return input == output
           && (input == juce::AudioChannelSet::mono()
               || input == juce::AudioChannelSet::stereo());
}

//==============================================================================
void MyFirstRotarySpeakerAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, false);
}

void MyFirstRotarySpeakerAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer,
                                                              juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);
    processInternal (buffer, true);
}

void MyFirstRotarySpeakerAudioProcessor::processInternal (juce::AudioBuffer<float>& buffer,
                                                         bool forceBypass)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto numSamples  = buffer.getNumSamples();
    const auto numChannels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto sampleRate = currentSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    const auto bypassed  = forceBypass || bypassParameter->load() > 0.5f;
    const auto wetTarget = bypassed ? 0.0f : mixParameter->load() * 0.01f;

    smoothedOutputGain.setTargetValue (juce::Decibels::decibelsToGain (outputParameter->load()));
    smoothedWet.setTargetValue (wetTarget);
    smoothedRate.setTargetValue (rateParameter->load());
    smoothedDepth.setTargetValue (juce::jlimit (0.0f, 1.0f, depthParameter->load() * 0.01f));
    smoothedDoppler.setTargetValue (juce::jlimit (0.0f, 1.0f, dopplerParameter->load() * 0.01f));
    smoothedWidth.setTargetValue (juce::jlimit (0.0f, 1.0f, widthParameter->load() * 0.01f));

    // Coefficients are sample-rate dependent, so they are built here and not on
    // the message thread. The split is Linkwitz-Riley (two Butterworth
    // sections), whose low and high bands sum to an all-pass.
    const auto crossover = waives::dsp::lowPass (sampleRate, crossoverParameter->load(), 0.7071067811865476);

    for (int channel = 0; channel < numChannels; ++channel)
    {
        lowPassA[(size_t) channel].setCoefficients (crossover);
        lowPassB[(size_t) channel].setCoefficients (crossover);
    }

    const auto baseDelaySamples = (float) (baseDelayMs * 0.001 * sampleRate);
    const auto swingSamples = (float) (maximumSwingMs * 0.001 * sampleRate);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const auto wet = smoothedWet.getNextValue();
        const auto outputGain = smoothedOutputGain.getNextValue();
        const auto rate = smoothedRate.getNextValue();
        const auto depth = smoothedDepth.getNextValue();
        const auto doppler = smoothedDoppler.getNextValue();
        const auto width = smoothedWidth.getNextValue();

        const auto hornAngle = rotorAngle (hornPhase);
        const auto drumAngle = rotorAngle (drumPhase);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            // The second microphone sits on the opposite side of the cabinet;
            // Width pulls it back towards the first one (0 % = mono).
            const auto micOffset = (float) (channel == 0 ? 0.0 : 0.5 * (double) width);

            const auto dry = buffer.getSample (channel, sample);

            const auto low = lowPassB[(size_t) channel].processSample (
                                 lowPassA[(size_t) channel].processSample (dry));
            // Complementary high band: low + high is the input exactly, so the
            // split cannot colour a static signal.
            const auto high = dry - low;

            const auto hornPhaseOffset = hornAngle + (float) (2.0 * pi * (double) micOffset);
            const auto drumPhaseOffset = drumAngle + (float) (2.0 * pi * (double) micOffset);

            // Distance from the microphone: 0 when the rotor faces it, 1 when
            // it points away. Amplitude and delay both follow it, so the level
            // peaks exactly where the pitch shift passes through zero, as in a
            // real cabinet.
            const auto hornDistanceAtMic = 0.5f - 0.5f * std::cos (hornPhaseOffset);
            const auto drumDistanceAtMic = 0.5f - 0.5f * std::cos (drumPhaseOffset);

            const auto hornGain = 1.0f - depth * hornDistanceAtMic;
            const auto drumGain = 1.0f - depth * drumDistanceAtMic;

            const auto hornDelaySamples = baseDelaySamples + doppler * swingSamples * hornDistanceAtMic;
            const auto drumDelaySamples = baseDelaySamples + doppler * swingSamples * drumDistanceAtMic;

            // Read before writing: the rotor taps the line the dry signal is
            // about to enter, so the delay is exactly the reported number of
            // samples and the Doppler modulation is a read-pointer move.
            const auto hornTapped = hornDelay.read (channel, hornDelaySamples);
            const auto drumTapped = drumDelay.read (channel, drumDelaySamples);

            hornDelay.write (channel, high);
            drumDelay.write (channel, low);

            const auto rotated = hornTapped * hornGain + drumTapped * drumGain;

            // Output trims the effect, not the dry side: a settled bypass or a
            // 0 % mix has to return the input unchanged whatever Output says.
            buffer.setSample (channel, sample,
                              dry * (1.0f - wet) + rotated * wet * outputGain);
        }

        hornDelay.advance();
        drumDelay.advance();

        hornPhase += rate / sampleRate;
        drumPhase += rate * drumRateRatio / sampleRate;

        if (hornPhase >= 1.0)
            hornPhase -= 1.0;

        if (drumPhase >= 1.0)
            drumPhase -= 1.0;
    }
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstRotarySpeakerAudioProcessor::createEditor()
{
    return new MyFirstRotarySpeakerAudioProcessorEditor (*this);
}

bool MyFirstRotarySpeakerAudioProcessor::hasEditor() const { return true; }

//==============================================================================
const juce::String MyFirstRotarySpeakerAudioProcessor::getName() const
{
    return "MyFirstRotarySpeaker";
}

bool MyFirstRotarySpeakerAudioProcessor::acceptsMidi() const  { return false; }
bool MyFirstRotarySpeakerAudioProcessor::producesMidi() const { return false; }
bool MyFirstRotarySpeakerAudioProcessor::isMidiEffect() const { return false; }

// The Doppler line is a few milliseconds long; nothing rings afterwards.
double MyFirstRotarySpeakerAudioProcessor::getTailLengthSeconds() const { return 0.1; }

//==============================================================================
int MyFirstRotarySpeakerAudioProcessor::getNumPrograms() { return 1; }
int MyFirstRotarySpeakerAudioProcessor::getCurrentProgram() { return 0; }
void MyFirstRotarySpeakerAudioProcessor::setCurrentProgram (int) {}
const juce::String MyFirstRotarySpeakerAudioProcessor::getProgramName (int) { return "Default"; }
void MyFirstRotarySpeakerAudioProcessor::changeProgramName (int, const juce::String&) {}

//==============================================================================
void MyFirstRotarySpeakerAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstRotarySpeakerAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    if (xml != nullptr && xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstRotarySpeakerAudioProcessor();
}
