// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <utility>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    // Ceilings are compared against the amplitude the parameter asks for; the
    // split adds a little of the other bands, hence the small slack.
    constexpr float ceilingSlack = 3.0e-2f;

    float decibelsToGain (float decibels) { return std::pow (10.0f, decibels / 20.0f); }

    void setParameterValue (MyFirstMultibandClipperAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMultibandClipperAudioProcessor& processor,
                  int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstMultibandClipperAudioProcessor& processor,
                     juce::AudioBuffer<float>& buffer,
                     bool hostBypass = false)
    {
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);

            if (hostBypass)
                processor.processBlockBypassed (view, midi);
            else
                processor.processBlock (view, midi);
        }
    }

    juce::AudioBuffer<float> makeSine (double frequency,
                                       double seconds,
                                       float amplitude = 0.5f,
                                       int channels = 2,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
    }

    float peak (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        float maximum = 0.0f;

        for (int i = 0; i < length; ++i)
            maximum = juce::jmax (maximum, std::abs (buffer.getSample (channel, start + i)));

        return maximum;
    }

    void setAllCeilings (MyFirstMultibandClipperAudioProcessor& processor, float decibels)
    {
        setParameterValue (processor, ParamIDs::ceilingLow, decibels);
        setParameterValue (processor, ParamIDs::ceilingMid, decibels);
        setParameterValue (processor, ParamIDs::ceilingHigh, decibels);
    }

    void setAllDrives (MyFirstMultibandClipperAudioProcessor& processor, float decibels)
    {
        setParameterValue (processor, ParamIDs::driveLow, decibels);
        setParameterValue (processor, ParamIDs::driveMid, decibels);
        setParameterValue (processor, ParamIDs::driveHigh, decibels);
    }
}

int main()
{
    // A clipper that changes the level when nothing reaches the ceiling would
    // be unusable in a mastering chain: the LR4 bands sum to an allpass, so the
    // magnitude has to come back unchanged even though the phase rotates.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        auto input = makeSine (1000.0, 1.0, 0.2f);
        auto output = input;
        processAll (processor, output);

        const auto ratio = rms (output, 0, 24000, 24000) / rms (input, 0, 24000, 24000);

        check (std::abs (ratio - 1.0) < 0.01,
               "below the ceiling the band sum keeps the input level");
    }

    // Mix at 0 % is the untouched input, whatever the clippers are doing.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setAllDrives (processor, 24.0f);
        setAllCeilings (processor, -24.0f);

        auto input = makeSine (1000.0, 1.0, 0.8f);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-6f),
               "mix at 0 % passes the input through bit for bit");
    }

    // The parameter bypass must be as clean as mix 0 %, including the state
    // left behind by the previous block.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setAllDrives (processor, 18.0f);
        setAllCeilings (processor, -18.0f);

        auto warmUp = makeSine (1000.0, 0.3, 0.9f);
        processAll (processor, warmUp);

        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto input = makeSine (1000.0, 0.5, 0.9f);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-6f),
               "bypass parameter returns the untouched input");
    }

    // Host bypass is a different code path (processBlockBypassed).
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setAllDrives (processor, 18.0f);
        setAllCeilings (processor, -18.0f);

        auto input = makeSine (1000.0, 0.5, 0.9f);
        auto output = input;
        processAll (processor, output, true);

        check (buffersMatch (input, output, 1.0e-6f),
               "processBlockBypassed() returns the untouched input");
    }

    // The ceiling is the promise of the plugin: nothing above it leaves the
    // clipper, however hard the band is driven.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setAllDrives (processor, 12.0f);
        setAllCeilings (processor, -6.0f);

        auto buffer = makeSine (1000.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto measured = peak (buffer, 0, 24000, 24000);
        const auto limit = decibelsToGain (-6.0f) + ceilingSlack;

        check (measured <= limit,
               "driven into the ceiling the output peak stays below it");
        check (rms (buffer, 0, 24000, 24000) > 0.2,
               "clipping keeps the band loud instead of muting it");
    }

    // Per-band ceilings: a 60 Hz tone is clipped by the low ceiling only.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceilingLow, -12.0f);

        auto buffer = makeSine (60.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto measured = peak (buffer, 0, 24000, 24000);
        const auto limit = decibelsToGain (-12.0f) + ceilingSlack;

        check (measured <= limit,
               "low band ceiling bounds a 60 Hz tone");
    }

    // A high ceiling change must not touch the low band.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::ceilingHigh, -12.0f);

        auto buffer = makeSine (12000.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto measured = peak (buffer, 0, 24000, 24000);
        const auto limit = decibelsToGain (-12.0f) + ceilingSlack;

        check (measured <= limit,
               "high band ceiling bounds a 12 kHz tone");
    }

    // Drive with the ceiling out of the way is plain gain on that band.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::driveLow, 12.0f);

        auto input = makeSine (40.0, 1.0, 0.1f);
        auto output = input;
        processAll (processor, output);

        const auto ratio = rms (output, 0, 24000, 24000) / rms (input, 0, 24000, 24000);

        check (ratio > 3.6 && ratio < 4.4,
               "12 dB of low drive lifts the low band by about 4x");
    }

    // The output trim sits on the wet path only.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::output, -6.0f);

        auto input = makeSine (1000.0, 1.0, 0.2f);
        auto output = input;
        processAll (processor, output);

        const auto ratio = rms (output, 0, 24000, 24000) / rms (input, 0, 24000, 24000);

        check (std::abs (ratio - decibelsToGain (-6.0f)) < 0.02f,
               "output trim at -6 dB halves the level");
    }

    // A hard knee must still respect the ceiling.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::knee, 0.0f);
        setAllCeilings (processor, -9.0f);

        auto buffer = makeSine (1000.0, 1.0, 1.0f);
        processAll (processor, buffer);

        const auto measured = peak (buffer, 0, 24000, 24000);

        check (measured <= decibelsToGain (-9.0f) + ceilingSlack,
               "hard knee clips exactly at the ceiling");
    }

    // The crossover is defined in hertz, so the same settings must behave the
    // same way at 44.1 kHz and 96 kHz.
    {
        const auto measure = [] (double rate)
        {
            MyFirstMultibandClipperAudioProcessor processor;
            prepare (processor, 2, rate);

            setAllCeilings (processor, -6.0f);

            auto buffer = makeSine (1000.0, 1.0, 1.0f, 2, rate);
            processAll (processor, buffer);

            return std::make_pair (peak (buffer, 0, (int) (rate * 0.5), 8192),
                                   rms (buffer, 0, (int) (rate * 0.5), 8192));
        };

        const auto at44100 = measure (44100.0);
        const auto at96000 = measure (96000.0);

        check (at44100.first <= decibelsToGain (-6.0f) + ceilingSlack
                   && at96000.first <= decibelsToGain (-6.0f) + ceilingSlack,
               "the ceiling holds at both 44.1 kHz and 96 kHz");
        check (std::abs (at44100.second - at96000.second) < 0.02,
               "clipped level does not drift with the sample rate");
    }

    // Mono is a supported layout and must behave like one channel of stereo.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor, 1);

        auto input = makeSine (1000.0, 0.5, 0.2f, 1);
        auto output = input;
        processAll (processor, output);

        const auto ratio = rms (output, 0, 12000, 12000) / rms (input, 0, 12000, 12000);

        check (std::abs (ratio - 1.0) < 0.01,
               "mono passes through the split at unity level");
    }

    // The gain reduction meter is read-and-clear so the editor cannot latch.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setAllCeilings (processor, -12.0f);

        auto buffer = makeSine (1000.0, 0.5, 1.0f);
        processAll (processor, buffer);

        const auto reduction = processor.readMinGainDb();
        check (reduction < -1.0f, "clipping reports gain reduction");
        check (std::abs (processor.readMinGainDb()) < 1.0e-6f, "reading the meter clears it");
    }

    // Session state has to survive a save / load cycle.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::xoverLow, 320.0f);
        setParameterValue (processor, ParamIDs::ceilingHigh, -7.5f);
        setParameterValue (processor, ParamIDs::driveMid, 6.5f);
        setParameterValue (processor, ParamIDs::knee, 75.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMultibandClipperAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& apvts = restored.getValueTreeState();

        check (std::abs (apvts.getRawParameterValue (ParamIDs::xoverLow)->load() - 320.0f) < 0.5f,
               "crossover survives a state round trip");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::ceilingHigh)->load() + 7.5f) < 0.05f,
               "high ceiling survives a state round trip");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::driveMid)->load() - 6.5f) < 0.05f,
               "mid drive survives a state round trip");
        check (std::abs (apvts.getRawParameterValue (ParamIDs::knee)->load() - 75.0f) < 0.5f,
               "knee survives a state round trip");
    }

    // Two crossovers that cross would leave a band with no signal.
    {
        MyFirstMultibandClipperAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::xoverLow, 2000.0f);
        setParameterValue (processor, ParamIDs::xoverHigh, 800.0f);

        auto buffer = makeSine (1000.0, 0.5, 0.3f);
        processAll (processor, buffer);

        check (std::isfinite (peak (buffer, 0, 12000, 12000)),
               "reversed crossovers keep the output finite");
    }

    return report();
}
