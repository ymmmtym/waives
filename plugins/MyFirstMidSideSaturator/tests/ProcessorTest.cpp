// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    enum Character { soft = 0, tape = 1, tube = 2 };

    void setParameterValue (MyFirstMidSideSaturatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideSaturatorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstMidSideSaturatorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // The wet path is delayed by the 2x resampler, and the dry path is delayed
    // by the same amount, so a pass-through is the input shifted by latency.
    bool buffersMatchDelayed (const juce::AudioBuffer<float>& actual,
                              const juce::AudioBuffer<float>& reference,
                              int latency,
                              float tolerance = 1.0e-5f)
    {
        if (actual.getNumChannels() != reference.getNumChannels()
            || actual.getNumSamples() != reference.getNumSamples())
            return false;

        for (int channel = 0; channel < actual.getNumChannels(); ++channel)
        {
            for (int i = 0; i < actual.getNumSamples(); ++i)
            {
                const auto expected = i >= latency ? reference.getSample (channel, i - latency)
                                                   : 0.0f;
                const auto value = actual.getSample (channel, i);

                if (! std::isfinite (value) || std::abs (value - expected) > tolerance)
                    return false;
            }
        }

        return true;
    }

    float peakBetween (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, start, length));

        return peak;
    }

    double meanOfChannel (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;
        const auto* samples = buffer.getReadPointer (channel);

        for (int i = 0; i < length; ++i)
            sum += samples[start + i];

        return length > 0 ? sum / (double) length : 0.0;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (samples[i]))
                    return false;
        }

        return true;
    }

    /** Single-bin DFT: returns the amplitude of one frequency in a window. */
    double toneAmplitude (const juce::AudioBuffer<float>& buffer, int channel,
                          int start, int length, double frequency)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);
        const auto* samples = buffer.getReadPointer (channel);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto s0 = (double) samples[start + i] + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        const auto power = s1 * s1 + s2 * s2 - coefficient * s1 * s2;

        return length > 0 ? 2.0 * std::sqrt (juce::jmax (0.0, power)) / (double) length : 0.0;
    }

    /** Mid/side encode of a stereo buffer, used to prove the two halves stay
        independent. */
    juce::AudioBuffer<float> toMidSide (const juce::AudioBuffer<float>& stereo)
    {
        juce::AudioBuffer<float> result (2, stereo.getNumSamples());

        for (int i = 0; i < stereo.getNumSamples(); ++i)
        {
            const auto left  = stereo.getSample (0, i);
            const auto right = stereo.getSample (1, i);

            result.setSample (0, i, (left + right) * 0.5f);
            result.setSample (1, i, (left - right) * 0.5f);
        }

        return result;
    }
}

int main()
{
    // Zero drive is a genuine identity: the shaped branch is faded in with the
    // gain, so the default patch must not colour the signal at all.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        // The wet path runs through the resampler, so 0 dB drive is level- and
        // spectrum-accurate rather than bit-exact. The dry paths below are the
        // ones that have to be sample accurate.
        const auto windowStart = (int) (sampleRate * 0.25);
        const auto windowLength = (int) (sampleRate * 0.2);
        const auto offsetDb = juce::Decibels::gainToDecibels (
            peakBetween (buffer, windowStart, windowLength)
            / peakBetween (reference, windowStart, windowLength));

        check (std::abs (offsetDb) < 0.05f,
               "0 dB drive keeps the level of a 100 % wet signal");
        check (processor.getLatencySamples() == processor.getLatency(),
               "the reported latency is the one the processor publishes");
    }

    // Mix at 0 % must reach for the dry path even with both drives up.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 18.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatchDelayed (buffer, reference, processor.getLatency()),
               "0 % mix returns the dry signal even with both drives engaged");
    }

    // Both bypass routes are independent code paths and both must keep the
    // latency the host already compensated for.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 18.0f);
        prepare (processor);

        // The wet path has to fade out before the bypass route is at unity, so
        // burn that ramp first and measure after it.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.1));
        settling.clear();
        processAll (processor, settling, true);

        auto hostBypassed = makeSine (1000.0, 0.5);
        const auto reference = hostBypassed;
        processAll (processor, hostBypassed, true);

        check (buffersMatchDelayed (hostBypassed, reference, processor.getLatency()),
               "processBlockBypassed() passes the input through at matched latency");
    }

    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 18.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto parameterBypassed = makeSine (1000.0, 0.5);
        const auto reference = parameterBypassed;
        processAll (processor, parameterBypassed);

        check (buffersMatchDelayed (parameterBypassed, reference, processor.getLatency()),
               "the bypass parameter passes the input through at matched latency");
    }

    // The whole point of the plugin: driving one half cannot touch the other.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::sideDrive, 24.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);   // identical channels: pure mid
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto side = toMidSide (buffer);

        float maximumSide = 0.0f;
        for (int i = 0; i < side.getNumSamples(); ++i)
            maximumSide = juce::jmax (maximumSide, std::abs (side.getSample (1, i)));

        juce::ignoreUnused (reference);
        check (maximumSide < 1.0e-6f,
               "side drive leaves the centre of the image untouched");
    }

    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 24.0f);
        prepare (processor);

        // Left = +x, Right = -x: the mid component is exactly zero, so nothing
        // on the mid path can change the result.
        auto buffer = makeSine (1000.0, 0.5);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
        const auto reference = buffer;

        processAll (processor, buffer);

        // Same input with the mid drive back at 0 dB: only the mid half changed,
        // and its input was exactly zero, so the two runs must agree exactly.
        MyFirstMidSideSaturatorAudioProcessor undisturbed;
        prepare (undisturbed);
        auto expected = reference;
        processAll (undisturbed, expected);

        check (buffersMatch (buffer, expected, 1.0e-6f),
               "mid drive leaves a pure-side signal untouched");
    }

    // Drive must actually saturate, and auto gain must absorb the level change.
    {
        const auto windowStart = (int) (sampleRate * 0.25);
        const auto windowLength = (int) (sampleRate * 0.2);

        MyFirstMidSideSaturatorAudioProcessor unfed;
        prepare (unfed);
        auto clean = makeSine (1000.0, 0.5);
        processAll (unfed, clean);
        const auto cleanPeak = peakBetween (clean, windowStart, windowLength);

        MyFirstMidSideSaturatorAudioProcessor driven;
        setParameterValue (driven, ParamIDs::midDrive, 18.0f);
        prepare (driven);
        auto saturated = makeSine (1000.0, 0.5);
        processAll (driven, saturated);
        const auto saturatedPeak = peakBetween (saturated, windowStart, windowLength);

        check (saturatedPeak > cleanPeak * 1.5f,
               "mid drive pushes a -6 dBFS sine into the curve and raises its level");

        MyFirstMidSideSaturatorAudioProcessor matched;
        setParameterValue (matched, ParamIDs::midDrive, 18.0f);
        setParameterValue (matched, ParamIDs::autoGain, 1.0f);
        prepare (matched);
        auto automatic = makeSine (1000.0, 0.5);
        processAll (matched, automatic);
        const auto matchedPeak = peakBetween (automatic, windowStart, windowLength);

        check (std::abs (juce::Decibels::gainToDecibels (matchedPeak / cleanPeak)) < 1.0f,
               "auto gain keeps the output level within 1 dB of the undriven signal");
    }

    // Harmonic content is the audible proof that the curve is running.
    {
        const auto windowStart = (int) (sampleRate * 0.5);
        // Whole cycles of both 200 Hz and 600 Hz, so the single-bin DFT does
        // not see leakage from the fundamental.
        constexpr int windowLength = 1200;

        MyFirstMidSideSaturatorAudioProcessor clean;
        prepare (clean);
        auto cleanTone = makeSine (200.0, 0.7);
        processAll (clean, cleanTone);
        const auto cleanThird = toneAmplitude (cleanTone, 0, windowStart, windowLength, 600.0);

        MyFirstMidSideSaturatorAudioProcessor driven;
        setParameterValue (driven, ParamIDs::midDrive, 18.0f);
        prepare (driven);
        auto drivenTone = makeSine (200.0, 0.7);
        processAll (driven, drivenTone);
        const auto drivenThird = toneAmplitude (drivenTone, 0, windowStart, windowLength, 600.0);
        const auto drivenFundamental = toneAmplitude (drivenTone, 0, windowStart, windowLength, 200.0);

        check (cleanThird < 1.0e-4, "0 dB drive adds no third harmonic");
        check (drivenThird > 0.01 && drivenThird > cleanThird * 50.0,
               "18 dB of mid drive generates a third harmonic");
        check (drivenFundamental > drivenThird, "the fundamental still dominates after 18 dB of drive");
    }

    // Every curve must stay bounded and offset-free, and the output trim must
    // scale the result exactly.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 24.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 24.0f);
        setParameterValue (processor, ParamIDs::character, (float) tube);
        prepare (processor);

        juce::AudioBuffer<float> hot (2, (int) sampleRate);
        for (int channel = 0; channel < hot.getNumChannels(); ++channel)
            for (int i = 0; i < hot.getNumSamples(); ++i)
                hot.setSample (channel, i, (i / 64) % 2 == 0 ? 1.0f : -1.0f);

        processAll (processor, hot);

        check (isFinite (hot), "a full-scale square wave at 24 dB into the tube curve stays finite");
        check (peakBetween (hot, 0, hot.getNumSamples()) < 4.0f,
               "the tube curve keeps the output bounded instead of running away");
        check (std::abs (meanOfChannel (hot, 0, (int) (sampleRate * 0.5), (int) (sampleRate * 0.4)))
                   < 1.0e-3,
               "the DC blocker removes the tube curve's offset");
    }

    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5);
        processAll (processor, buffer);

        const auto peak = peakBetween (buffer, (int) (sampleRate * 0.25), (int) (sampleRate * 0.2));

        check (std::abs (juce::Decibels::gainToDecibels (peak / 0.5f) + 6.0f) < 0.1f,
               "-6 dB output trim scales the pass-through by exactly 6 dB");
    }

    // A mono session has no side signal at all; the mid path still has to work.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 18.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, 0.5f * std::sin (2.0 * juce::MathConstants<double>::pi
                                                     * 1000.0 * (double) i / sampleRate));
        const auto reference = buffer;

        processAll (processor, buffer);

        check (isFinite (buffer)
                   && ! buffersMatchDelayed (buffer, reference, processor.getLatency()),
               "a mono session is saturated through the mid path");
    }

    // Saving and restoring has to bring every parameter back.
    {
        MyFirstMidSideSaturatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midDrive, 12.0f);
        setParameterValue (processor, ParamIDs::sideDrive, 6.0f);
        setParameterValue (processor, ParamIDs::character, (float) tape);
        setParameterValue (processor, ParamIDs::autoGain, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstMidSideSaturatorAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto& apvts = restored.getValueTreeState();
        const auto mid = apvts.getRawParameterValue (ParamIDs::midDrive)->load();
        const auto side = apvts.getRawParameterValue (ParamIDs::sideDrive)->load();
        const auto characterIndex = apvts.getRawParameterValue (ParamIDs::character)->load();
        const auto automaticGain = apvts.getRawParameterValue (ParamIDs::autoGain)->load();

        check (std::abs (mid - 12.0f) < 0.01f && std::abs (side - 6.0f) < 0.01f
                   && std::abs (characterIndex - (float) tape) < 0.01f
                   && automaticGain > 0.5f,
               "the state round-trips drives, character and auto gain");
    }

    return report();
}
