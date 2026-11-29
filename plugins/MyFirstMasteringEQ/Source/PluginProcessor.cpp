#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "PeakResponse.h"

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
    // stable. JUCE's default formatting prints 7 decimals for continuous ranges,
    // which does not survive that round trip, so each parameter formats itself.
    juce::String formatFrequency (float hz, int)
    {
        // Rounding first keeps 999.99 Hz (a float round-trip of 1 kHz) on the kHz side.
        if (std::round (hz) >= 1000.0f)
            return juce::String (hz / 1000.0f, 2) + " kHz";

        return juce::String (hz, 1) + " Hz";
    }

    float parseFrequency (const juce::String& text)
    {
        const auto trimmed = text.trim();
        const auto numeric = trimmed.getFloatValue();

        return trimmed.containsIgnoreCase ("k") ? numeric * 1000.0f : numeric;
    }

    juce::String formatDecibels (float db, int) { return juce::String (db, 2) + " dB"; }
    juce::String formatQ (float q, int)         { return juce::String (q, 2); }

    // Starting points for the jobs this band does most often in mastering.
    // Values are the real units the parameters use, so a preset cannot fall
    // outside a range by accident.
    struct FactoryPreset
    {
        const char* name;
        float frequency;
        float gainDb;
        float q;
    };

    constexpr FactoryPreset factoryPresets[] = {
        { "Flat",           1000.0f,  0.0f, 1.0f },
        { "Low end trim",     80.0f, -2.0f, 0.7f },
        { "Presence",       3000.0f,  1.5f, 1.0f },
        { "Air",           12000.0f,  2.0f, 0.7f },
    };

    constexpr int numFactoryPresets = (int) (sizeof (factoryPresets) / sizeof (factoryPresets[0]));

    // Ramp lengths, in seconds of real time. They are re-applied whenever the
    // oversampling factor changes, so they mean the same at 1x, 2x and 4x.
    constexpr double bandSmoothingSeconds = 0.02;
    constexpr double mixSmoothingSeconds  = 0.01;
    constexpr double bypassFadeSeconds    = 0.01;
}

//==============================================================================
juce::AudioProcessorValueTreeState::ParameterLayout
MyFirstMasteringEQAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // Band 1 keeps the plain names it had as a one-band plugin.
    const auto suffixFor = [] (int band)
    {
        return band == 0 ? juce::String() : " " + juce::String (band + 1);
    };

    // The AU wrapper sorts parameters by version hint and then by identifier
    // hash, and hosts address automation by that position. Each release that
    // added bands got a hint of its own, so no automation index published by an
    // earlier version ever moves: hint 1 is v0.1.0 (band 1 and the bypass
    // switch), hint 2 is v0.3.0 (bands 2..4 and their bypasses), hint 3 is
    // v0.4.0 (bands 5..8 and their bypasses).
    constexpr int legacyVersionHint  = 1;
    constexpr int v03BandVersionHint = 2;
    constexpr int v04BandVersionHint = 3;

    const auto versionHintForBand = [] (int band)
    {
        if (band == 0)
            return legacyVersionHint;

        return band < 4 ? v03BandVersionHint : v04BandVersionHint;
    };

    // Band 1's bypass did not exist in v0.1.0, so unlike the band itself it was
    // published with hint 2. Moving it to hint 1 would shift it within the AU's
    // sorted parameter list and hand its automation lane to another parameter.
    const auto versionHintForBandBypass = [] (int band)
    {
        return band < 4 ? v03BandVersionHint : v04BandVersionHint;
    };

    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        const auto index = (size_t) band;
        const auto suffix = suffixFor (band);
        const int versionHint = versionHintForBand (band);

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::frequency[index], versionHint },
            "Frequency" + suffix,
            makeLogRange (20.0f, 20000.0f, 1000.0f),
            1000.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Hz")
                .withStringFromValueFunction (formatFrequency)
                .withValueFromStringFunction (parseFrequency)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::gain[index], versionHint },
            "Gain" + suffix,
            juce::NormalisableRange<float> { -18.0f, 18.0f, 0.01f },
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction (formatDecibels)));

        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { ParamIDs::q[index], versionHint },
            "Q" + suffix,
            makeLogRange (0.1f, 10.0f, 1.0f),
            1.0f,
            juce::AudioParameterFloatAttributes().withLabel ("Q")
                .withStringFromValueFunction (formatQ)));
    }

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::bypass, legacyVersionHint },
        "Bypass",
        false));

    // v0.5.0 parameter: the bands run at the session rate, twice it, or four
    // times it. Off by default, so the sound of an existing session does not
    // change when the plugin is updated.
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { ParamIDs::oversampling, 4 },
        "Oversampling",
        juce::StringArray { "1x", "2x", "4x" },
        0));

    // Each generation of band bypasses sorts after everything published before
    // it.
    for (int band = 0; band < ParamIDs::numBands; ++band)
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::bandBypass[(size_t) band], versionHintForBandBypass (band) },
            "Band" + suffixFor (band) + " Bypass",
            false));

    return layout;
}

MyFirstMasteringEQAudioProcessor::MyFirstMasteringEQAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    bypassParameter = apvts.getRawParameterValue (ParamIDs::bypass);

    // Read-only views of the APVTS atomics: safe to load from the audio thread.
    for (int band = 0; band < ParamIDs::numBands; ++band)
    {
        const auto index = (size_t) band;

        bands[index].frequencyParameter = apvts.getRawParameterValue (ParamIDs::frequency[index]);
        bands[index].gainParameter      = apvts.getRawParameterValue (ParamIDs::gain[index]);
        bands[index].qParameter         = apvts.getRawParameterValue (ParamIDs::q[index]);
        bands[index].bypassParameter    = apvts.getRawParameterValue (ParamIDs::bandBypass[index]);
    }

    oversamplingParameter = apvts.getRawParameterValue (ParamIDs::oversampling);

    // Created here rather than in prepareToPlay() so the audio thread never
    // allocates one; prepareToPlay() only sizes them.
    // useIntegerLatency adds the fractional delay the IIR stages need, so the
    // latency the host compensates is the latency the signal actually gets.
    oversampler2x = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
    oversampler4x = std::make_unique<juce::dsp::Oversampling<float>> (
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);

    // setLatencySamples() takes the listener lock, so the audio thread never
    // calls it: it publishes the value and this timer hands it over.
    if (juce::MessageManager::existsAndIsCurrentThread())
        startTimerHz (10);

    // B starts as a copy of A, so the first switch does not land on an empty slot.
    storeActiveAbSnapshot();
    abSnapshots[1] = abSnapshots[0].createCopy();
}

MyFirstMasteringEQAudioProcessor::~MyFirstMasteringEQAudioProcessor() = default;

//==============================================================================
void MyFirstMasteringEQAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    currentBlockSize.store (samplesPerBlock, std::memory_order_relaxed);
    activeChannels.store (juce::jmin (getTotalNumInputChannels(), getTotalNumOutputChannels()),
                          std::memory_order_relaxed);

    constexpr double smoothingSeconds = bandSmoothingSeconds;

    for (int index = 0; index < ParamIDs::numBands; ++index)
    {
        auto& band = bands[(size_t) index];

        band.smoothedFrequency.reset (sampleRate, smoothingSeconds);
        band.smoothedGainDb.reset (sampleRate, smoothingSeconds);
        band.smoothedQ.reset (sampleRate, smoothingSeconds);

        // Start on the current parameter values so the first block is not a ramp
        // from a stale value.
        band.smoothedFrequency.setCurrentAndTargetValue (band.frequencyParameter->load());
        band.smoothedGainDb.setCurrentAndTargetValue (band.gainParameter->load());
        band.smoothedQ.setCurrentAndTargetValue (band.qParameter->load());

        band.smoothedMix.reset (sampleRate, mixSmoothingSeconds);
        band.smoothedMix.setCurrentAndTargetValue (bandMixTarget (index));

        for (auto& filter : band.filters)
            filter.reset();
    }

    // 10 ms is long enough to be inaudible and short enough to feel instant.
    smoothedWet.reset (sampleRate, bypassFadeSeconds);
    smoothedWet.setCurrentAndTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    dryBuffer.setSize (juce::jmax (1, getTotalNumOutputChannels()),
                       juce::jmax (1, samplesPerBlock),
                       false, true, false);

    // Sizing allocates, so it happens here and never on the audio thread.
    const auto maximumBlock = (size_t) juce::jmax (1, samplesPerBlock);
    oversampler2x->initProcessing (maximumBlock);
    oversampler4x->initProcessing (maximumBlock);

    // Preparation restores the wet value, so a duck that was in flight is over.
    switchingOversampling = false;

    // Room for the resampler latency, which is a handful of samples.
    dryDelayBuffer.setSize (juce::jmax (1, getTotalNumOutputChannels()), 512, false, true, false);
    dryDelayBuffer.clear();
    dryDelayWriteIndex = 0;

    applyOversamplingFactor (oversamplingFactorFor (oversamplingParameter->load()));

    updateFilterCoefficients();
}

float MyFirstMasteringEQAudioProcessor::bandMixTarget (int band) const noexcept
{
    const auto& state = bands[(size_t) band];

    if (state.bypassParameter->load() > 0.5f)
        return 0.0f;

    const auto solo = soloBand.load (std::memory_order_relaxed);

    return solo >= 0 && solo != band ? 0.0f : 1.0f;
}

void MyFirstMasteringEQAudioProcessor::setSoloBand (int band) noexcept
{
    soloBand.store (juce::isPositiveAndBelow (band, ParamIDs::numBands) ? band : -1,
                    std::memory_order_relaxed);
}

void MyFirstMasteringEQAudioProcessor::updateFilterCoefficients() noexcept
{
    // The bands run at the oversampled rate, so that is what the coefficients
    // have to be designed for.
    const auto sampleRate = processingSampleRate.load (std::memory_order_relaxed);

    if (sampleRate <= 0.0)
        return;

    // At unity gain the biquad is only mathematically transparent: on hardware
    // with fused multiply-add (Apple silicon) the residual is not bit-exact, so
    // snap to an exact pass-through instead. The audible difference at this
    // threshold is below 0.001 dB.
    constexpr float transparentThresholdDb = 1.0e-3f;

    for (auto& band : bands)
    {
        const auto gainDb = band.smoothedGainDb.getCurrentValue();
        const bool transparent = std::abs (gainDb) < transparentThresholdDb;

        // Everything returns by value, so this never allocates and is safe to
        // call from the audio thread.
        const auto normalised = transparent
            ? waives::peak::identity()
            : waives::peak::normalise (waives::peak::makePeakCoefficients (
                  sampleRate,
                  { band.smoothedFrequency.getCurrentValue(), gainDb,
                    band.smoothedQ.getCurrentValue() }));

        for (auto& filter : band.filters)
        {
            // A leftover z1/z2 would leak the previous tail into the first
            // samples, so a band that turns transparent starts from zero.
            if (transparent)
                filter.reset();

            filter.setCoefficients (normalised);
        }
    }
}

void MyFirstMasteringEQAudioProcessor::releaseResources()
{
    // The analyser is deliberately left alone: its ring belongs to the audio
    // thread, while the editor's timer reads it from the message thread, and
    // releaseResources() is not guaranteed to run on either. Stale samples age
    // out of the four-frame buffer as soon as audio comes back.
}

bool MyFirstMasteringEQAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& mainOutput = layouts.getMainOutputChannelSet();

    if (mainOutput != juce::AudioChannelSet::mono()
        && mainOutput != juce::AudioChannelSet::stereo())
        return false;

    return mainOutput == layouts.getMainInputChannelSet();
}

void MyFirstMasteringEQAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                                     juce::MidiBuffer& midiMessages)
{
    juce::ignoreUnused (midiMessages);

    // 1) Denormals: once a filter with feedback is running, decaying tails can
    //    fall into denormal range and cost huge CPU. This sets the FTZ/DAZ flags.
    juce::ScopedNoDenormals noDenormals;

    // 2) The buffer belongs to the host and already contains the input audio.
    //    Output channels without a matching input must be silent.
    const int numSamples = buffer.getNumSamples();
    const int numOutputChannels = juce::jmin (getTotalNumOutputChannels(), buffer.getNumChannels());

    for (int channel = getTotalNumInputChannels(); channel < numOutputChannels; ++channel)
        buffer.clear (channel, 0, numSamples);

    const int channelsToProcess = juce::jmin (numOutputChannels, (int) bands.front().filters.size());

    // 3) Retuning happens inside processWet(), which only recomputes while a
    //    parameter is moving.
    for (auto& band : bands)
    {
        band.smoothedFrequency.setTargetValue (band.frequencyParameter->load());
        band.smoothedGainDb.setTargetValue (band.gainParameter->load());
        band.smoothedQ.setTargetValue (band.qParameter->load());
    }

    for (int index = 0; index < ParamIDs::numBands; ++index)
        bands[(size_t) index].smoothedMix.setTargetValue (bandMixTarget (index));

    // The duck that guards an oversampling switch owns the wet target until it
    // has landed, so the bypass value must not fight it block after block.
    if (! switchingOversampling)
        smoothedWet.setTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);

    // 3b) A new oversampling factor is applied once the wet path has faded out,
    //     so the switch cannot click.
    updateOversampling();

    // 4) The host may pass a block longer than the one announced in
    //    prepareToPlay(), so the dry copy is filled in chunks of its own size
    //    rather than reallocating on the audio thread.
    const int chunkSize = juce::jmax (1, dryBuffer.getNumSamples());

    for (int start = 0; start < numSamples; start += chunkSize)
    {
        const int length = juce::jmin (chunkSize, numSamples - start);
        processChunk (buffer, start, length, channelsToProcess);
    }

    activeChannels.store (numOutputChannels, std::memory_order_relaxed);
}

void MyFirstMasteringEQAudioProcessor::processChunk (juce::AudioBuffer<float>& buffer,
                                                     int start,
                                                     int length,
                                                     int channelsToProcess)
{
    // Dry audio is only needed while the wet signal is being faded in or out: a
    // fully processed block works in place, and a fully bypassed block is left
    // untouched. The filter still runs while bypassed so that its state tracks
    // the input and the fade-in starts from a settled filter.
    const auto ringSize = dryDelayBuffer.getNumSamples();
    bool needsDry = (smoothedWet.isSmoothing() || smoothedWet.getCurrentValue() < 1.0f) && ringSize > 0;

    // The wet path comes back delayed by the resampler, so the dry copy is taken
    // through a delay of the same length: the fade mixes one instant of audio,
    // and a bypassed plugin delays the track by the same amount as a processed
    // one. The ring is fed even when no dry copy is needed, so it never holds
    // stale audio when a fade starts.
    const auto delaySamples = juce::jlimit (0, juce::jmax (0, ringSize - 1),
                                            reportedLatency.load (std::memory_order_relaxed));
    auto writeIndex = dryDelayWriteIndex;

    for (int i = 0; i < length && ringSize > 0; ++i)
    {
        const auto readIndex = (writeIndex + ringSize - delaySamples) % ringSize;

        for (int channel = 0; channel < channelsToProcess; ++channel)
        {
            dryDelayBuffer.setSample (channel, writeIndex, buffer.getSample (channel, start + i));

            if (needsDry)
                dryBuffer.setSample (channel, i, dryDelayBuffer.getSample (channel, readIndex));
        }

        writeIndex = (writeIndex + 1) % ringSize;
    }

    dryDelayWriteIndex = writeIndex;

    const auto factor = activeOversamplingFactor.load (std::memory_order_relaxed);

    if (factor == 1)
    {
        processWet (buffer, start, length, channelsToProcess);
    }
    else
    {
        // The bands run on the upsampled copy; the dry/wet fade below stays at
        // the session rate, so the two sides always line up.
        auto block = juce::dsp::AudioBlock<float> (buffer)
                         .getSubBlock ((size_t) start, (size_t) length)
                         .getSubsetChannelBlock (0, (size_t) channelsToProcess);

        auto& oversampler = factor == 2 ? *oversampler2x : *oversampler4x;
        auto upsampled = oversampler.processSamplesUp (block);

        float* channelPointers[2] { upsampled.getChannelPointer (0),
                                    upsampled.getChannelPointer (channelsToProcess > 1 ? 1 : 0) };

        juce::AudioBuffer<float> view (channelPointers, channelsToProcess,
                                       (int) upsampled.getNumSamples());

        processWet (view, 0, view.getNumSamples(), channelsToProcess);
        oversampler.processSamplesDown (block);
    }

    if (needsDry)
    {
        // One ramp step per sample, applied to every channel, so the fade lands
        // on the same point in all of them.
        for (int i = 0; i < length; ++i)
        {
            const auto wetAmount = smoothedWet.getNextValue();

            for (int channel = 0; channel < channelsToProcess; ++channel)
            {
                auto* samples = buffer.getWritePointer (channel) + start;
                const auto dry = dryBuffer.getSample (channel, i);

                samples[i] = dry + (samples[i] - dry) * wetAmount;
            }
        }
    }

    // The graph shows what leaves the plugin, so the tap is after the fade.
    spectrumAnalyzer.push (buffer, start, length, channelsToProcess);
}

void MyFirstMasteringEQAudioProcessor::processWet (juce::AudioBuffer<float>& buffer,
                                                   int start,
                                                   int length,
                                                   int channelsToProcess)
{
    // The bands are chained, so each sample runs through them in turn - with one
    // twist: a band that is bypassed (or muted by a solo) is faded out rather
    // than switched off, so the biquads always see the signal and re-enabling a
    // band starts from live state instead of a stale tail.
    const auto processRange = [this, &buffer, channelsToProcess] (int rangeStart, int rangeLength)
    {
        std::array<float, ParamIDs::numBands> mix {};

        for (int i = 0; i < rangeLength; ++i)
        {
            // The fade is advanced once per sample, not once per channel, so a
            // stereo block does not ramp at double speed.
            for (int index = 0; index < ParamIDs::numBands; ++index)
                mix[(size_t) index] = bands[(size_t) index].smoothedMix.getNextValue();

            for (int channel = 0; channel < channelsToProcess; ++channel)
            {
                auto* samples = buffer.getWritePointer (channel, rangeStart);
                auto value = samples[i];

                for (int index = 0; index < ParamIDs::numBands; ++index)
                {
                    const auto filtered = bands[(size_t) index].filters[(size_t) channel]
                                              .processSample (value);

                    value += mix[(size_t) index] * (filtered - value);
                }

                samples[i] = value;
            }
        }
    };

    bool isSmoothing = false;

    for (const auto& band : bands)
        isSmoothing = isSmoothing || band.isSmoothing();

    if (! isSmoothing)
    {
        processRange (start, length);
        return;
    }

    // Advance the ramp in bounded steps instead of once per host block: a block
    // longer than the ramp would otherwise jump straight to the target and the
    // smoothing would never be heard.
    constexpr int maximumRetuneInterval = 32;

    for (int offset = 0; offset < length; offset += maximumRetuneInterval)
    {
        const int step = juce::jmin (maximumRetuneInterval, length - offset);

        for (auto& band : bands)
        {
            band.smoothedFrequency.skip (step);
            band.smoothedGainDb.skip (step);
            band.smoothedQ.skip (step);
        }

        updateFilterCoefficients();
        processRange (start + offset, step);
    }
}

//==============================================================================
juce::ValueTree MyFirstMasteringEQAudioProcessor::extractParameters (const juce::ValueTree& state)
{
    juce::ValueTree parameters (state.getType());

    for (int i = 0; i < state.getNumChildren(); ++i)
    {
        const auto child = state.getChild (i);

        // Parameter children are the ones that carry an id; anything else is a
        // wrapper this class added for the session file.
        if (child.hasProperty ("id"))
            parameters.appendChild (child.createCopy(), nullptr);
    }

    return parameters;
}

void MyFirstMasteringEQAudioProcessor::storeActiveAbSnapshot()
{
    auto snapshot = extractParameters (apvts.copyState());

    // The preset name the host shows belongs to the sound, so it travels with it.
    snapshot.setProperty ("programIndex", getCurrentProgram(), nullptr);

    abSnapshots[(size_t) getActiveAbSlot()] = snapshot;
}

void MyFirstMasteringEQAudioProcessor::recallAbSnapshot (int slot)
{
    const auto& snapshot = abSnapshots[(size_t) slot];

    if (! snapshot.isValid())
        return;

    // The tree holds each parameter's real value (6.0 dB, 1000 Hz), while the
    // host API speaks normalised ones.
    for (int i = 0; i < snapshot.getNumChildren(); ++i)
    {
        const auto child = snapshot.getChild (i);
        auto* parameter = apvts.getParameter (child["id"].toString());

        if (parameter != nullptr)
            parameter->setValueNotifyingHost (
                parameter->convertTo0to1 ((float) (double) child["value"]));
    }

    const auto program = (int) snapshot.getProperty ("programIndex", 0);
    currentProgram.store (juce::jlimit (0, numFactoryPresets - 1, program), std::memory_order_relaxed);
}

void MyFirstMasteringEQAudioProcessor::setActiveAbSlot (int slot)
{
    if (! juce::isPositiveAndBelow (slot, 2) || slot == getActiveAbSlot())
        return;

    const juce::ScopedLock lock (abLock);

    storeActiveAbSnapshot();
    activeAbSlot.store (slot, std::memory_order_relaxed);
    recallAbSnapshot (slot);
}

void MyFirstMasteringEQAudioProcessor::copyActiveAbSlotToOther()
{
    const juce::ScopedLock lock (abLock);

    storeActiveAbSnapshot();
    abSnapshots[(size_t) (1 - getActiveAbSlot())] = abSnapshots[(size_t) getActiveAbSlot()].createCopy();
}

//==============================================================================
int MyFirstMasteringEQAudioProcessor::oversamplingFactorFor (float choiceIndex) noexcept
{
    const auto index = juce::jlimit (0, 2, (int) std::lround (choiceIndex));

    return index == 0 ? 1 : (index == 1 ? 2 : 4);
}

void MyFirstMasteringEQAudioProcessor::retuneSmoothing (double processingRate) noexcept
{
    if (processingRate <= 0.0)
        return;

    for (auto& band : bands)
    {
        // reset() keeps the target and moves the current value onto it, which is
        // what a switch wants: no ramp is left running at the old rate.
        band.smoothedFrequency.reset (processingRate, bandSmoothingSeconds);
        band.smoothedGainDb.reset (processingRate, bandSmoothingSeconds);
        band.smoothedQ.reset (processingRate, bandSmoothingSeconds);
        band.smoothedMix.reset (processingRate, mixSmoothingSeconds);
    }

    // The wet fade is advanced once per session-rate sample (the mix loop runs at
    // the session rate), so it keeps the session rate even at 4x.
    smoothedWet.reset (juce::jmax (1.0, getCurrentSampleRate()), bypassFadeSeconds);
}

void MyFirstMasteringEQAudioProcessor::applyOversamplingFactor (int factor) noexcept
{
    activeOversamplingFactor.store (factor, std::memory_order_relaxed);

    const auto processingRate = getCurrentSampleRate() * (double) factor;
    processingSampleRate.store (processingRate, std::memory_order_relaxed);

    retuneSmoothing (processingRate);

    // The host has to compensate the delay the resampling filters add. The value
    // is published here and handed to the host on the message thread.
    reportedLatency.store (factor == 2 ? (int) std::lround (oversampler2x->getLatencyInSamples())
                           : factor == 4 ? (int) std::lround (oversampler4x->getLatencyInSamples())
                                         : 0,
                           std::memory_order_relaxed);
    publishLatency();

    // A chain that sat out the last stretch still holds its old resampler state,
    // so both start from silence and a switch cannot replay an old tail.
    oversampler2x->reset();
    oversampler4x->reset();

    for (auto& band : bands)
        for (auto& filter : band.filters)
            filter.reset();

    updateFilterCoefficients();
}

void MyFirstMasteringEQAudioProcessor::updateOversampling() noexcept
{
    const auto requested = oversamplingFactorFor (oversamplingParameter->load());

    if (requested == getOversamplingFactor())
    {
        switchingOversampling = false;
        return;
    }

    // Duck to dry with the same ramp the bypass uses, switch when it lands, then
    // fade back in. Without the duck the state reset would be a click.
    if (! switchingOversampling)
    {
        switchingOversampling = true;
        smoothedWet.setTargetValue (0.0f);
        return;
    }

    if (smoothedWet.isSmoothing() || smoothedWet.getCurrentValue() > 0.0f)
        return;

    applyOversamplingFactor (requested);
    switchingOversampling = false;
    smoothedWet.setTargetValue (bypassParameter->load() > 0.5f ? 0.0f : 1.0f);
}

void MyFirstMasteringEQAudioProcessor::publishLatency() noexcept
{
    // setLatencySamples() takes the listener lock and calls the host's listeners,
    // so it belongs on the message thread. The audio thread only stores the value.
    if (! juce::MessageManager::existsAndIsCurrentThread())
        return;

    const auto latency = reportedLatency.load (std::memory_order_relaxed);

    if (latency != getLatencySamples())
        setLatencySamples (latency);
}

void MyFirstMasteringEQAudioProcessor::timerCallback()
{
    publishLatency();
}

//==============================================================================
juce::AudioProcessorEditor* MyFirstMasteringEQAudioProcessor::createEditor()
{
    return new MyFirstMasteringEQAudioProcessorEditor (*this);
}

bool MyFirstMasteringEQAudioProcessor::hasEditor() const
{
    return true;
}

//==============================================================================
const juce::String MyFirstMasteringEQAudioProcessor::getName() const
{
    return "MyFirstMasteringEQ";
}

bool MyFirstMasteringEQAudioProcessor::acceptsMidi() const
{
    return false;
}

bool MyFirstMasteringEQAudioProcessor::producesMidi() const
{
    return false;
}

bool MyFirstMasteringEQAudioProcessor::isMidiEffect() const
{
    return false;
}

double MyFirstMasteringEQAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

//==============================================================================
int MyFirstMasteringEQAudioProcessor::getNumPrograms()
{
    return numFactoryPresets;
}

int MyFirstMasteringEQAudioProcessor::getCurrentProgram()
{
    return currentProgram.load (std::memory_order_relaxed);
}

void MyFirstMasteringEQAudioProcessor::setCurrentProgram (int index)
{
    applyFactoryPreset (index);
}

void MyFirstMasteringEQAudioProcessor::applyFactoryPreset (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return;

    const auto& preset = factoryPresets[index];

    // Notifying the host keeps its preset display and automation in step.
    const auto apply = [this] (const char* parameterID, float realValue)
    {
        auto* parameter = apvts.getParameter (parameterID);

        jassert (parameter != nullptr);

        if (parameter != nullptr)
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    };

    apply (ParamIDs::frequency[0], preset.frequency);
    apply (ParamIDs::gain[0], preset.gainDb);
    apply (ParamIDs::q[0], preset.q);

    // A preset describes the whole sound, so the other bands go flat. Their
    // frequency and Q are left alone so the layout the user built survives.
    for (int band = 1; band < ParamIDs::numBands; ++band)
        apply (ParamIDs::gain[(size_t) band], 0.0f);

    // A bypassed band would swallow part of the preset, so every band comes back
    // on. Solo is not touched: it is not saved and not part of the sound.
    for (int band = 0; band < ParamIDs::numBands; ++band)
        apply (ParamIDs::bandBypass[(size_t) band], 0.0f);

    currentProgram.store (index, std::memory_order_relaxed);
}

const juce::String MyFirstMasteringEQAudioProcessor::getProgramName (int index)
{
    if (index < 0 || index >= numFactoryPresets)
        return {};

    return factoryPresets[index].name;
}

void MyFirstMasteringEQAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    // The presets are fixed, so there is nothing to rename.
    juce::ignoreUnused (index, newName);
}

//==============================================================================
void MyFirstMasteringEQAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    juce::ValueTree state;

    {
        const juce::ScopedLock lock (abLock);

        storeActiveAbSnapshot();

        // Parameters only: the tree the host last restored may still carry the
        // A/B wrappers, and copying them forward would nest a copy each save.
        state = extractParameters (apvts.copyState());

        // The parameters carry the sound; the index only restores which preset
        // name the host and the editor show.
        state.setProperty ("programIndex", getCurrentProgram(), nullptr);
        state.setProperty ("abSlot", getActiveAbSlot(), nullptr);

        for (int slot = 0; slot < 2; ++slot)
        {
            juce::ValueTree wrapper (slot == 0 ? "AB_A" : "AB_B");
            wrapper.appendChild (abSnapshots[(size_t) slot].createCopy(), nullptr);
            state.appendChild (wrapper, nullptr);
        }
    }

    const std::unique_ptr<juce::XmlElement> xml (state.createXml());

    if (xml != nullptr)
        copyXmlToBinary (*xml, destData);
}

void MyFirstMasteringEQAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, sizeInBytes));

    // Unknown or corrupt state: keep the current parameter values.
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType()))
        return;

    const auto loaded = juce::ValueTree::fromXml (*xml);

    apvts.replaceState (extractParameters (loaded));

    const auto index = (int) loaded.getProperty ("programIndex", 0);
    currentProgram.store (juce::jlimit (0, numFactoryPresets - 1, index),
                          std::memory_order_relaxed);

    const juce::ScopedLock lock (abLock);

    for (int slot = 0; slot < 2; ++slot)
    {
        const auto wrapper = loaded.getChildWithName (slot == 0 ? "AB_A" : "AB_B");
        const auto stored = wrapper.getNumChildren() > 0 ? wrapper.getChild (0) : juce::ValueTree();

        if (! stored.isValid())
        {
            abSnapshots[(size_t) slot] = juce::ValueTree();
            continue;
        }

        // The preset name travels with the slot, and dropping it here would make
        // the next save differ from the one just loaded.
        abSnapshots[(size_t) slot] = extractParameters (stored);
        abSnapshots[(size_t) slot].setProperty ("programIndex",
                                                stored.getProperty ("programIndex", index), nullptr);
    }

    activeAbSlot.store (juce::jlimit (0, 1, (int) loaded.getProperty ("abSlot", 0)),
                        std::memory_order_relaxed);

    // A session saved before A/B existed has no slots: both start from what was
    // just loaded, so the first switch cannot silently wipe the sound.
    for (auto& snapshot : abSnapshots)
        if (! snapshot.isValid())
        {
            storeActiveAbSnapshot();
            break;
        }

    for (auto& snapshot : abSnapshots)
        if (! snapshot.isValid())
            snapshot = abSnapshots[(size_t) getActiveAbSlot()].createCopy();
}

//==============================================================================
// Entry point every JUCE plugin wrapper (VST3, AU, CLAP, standalone) calls to
// create the processor instance.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MyFirstMasteringEQAudioProcessor();
}
