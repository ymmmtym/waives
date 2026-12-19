// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstTransientEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTransientEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstTransientEQAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    /** A train of short sine bursts, i.e. something with real attacks in it. */
    /** The transient meter holds the peak of one block, so read it after
        every block and keep the largest. */
    float peakTransientAmount (MyFirstTransientEQAudioProcessor& processor,
                               juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;
        juce::MidiBuffer midi;

        for (int start = 0; start < buffer.getNumSamples(); start += blockSize)
        {
            const auto length = juce::jmin (blockSize, buffer.getNumSamples() - start);

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(),
                                           buffer.getNumChannels(), start, length);
            processor.processBlock (view, midi);
            peak = juce::jmax (peak, processor.getTransientAmount());
        }

        return peak;
    }

    juce::AudioBuffer<float> makeBursts (double frequency, double seconds, float amplitude,
                                         double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        buffer.clear();

        const auto period = (int) (rate * 0.1);
        const auto burstLength = (int) (rate * 0.02);
        const auto fadeLength = (int) (rate * 0.002);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int start = 0; start < buffer.getNumSamples(); start += period)
            {
                for (int i = 0; i < burstLength && start + i < buffer.getNumSamples(); ++i)
                {
                    const auto phase = 2.0 * juce::MathConstants<double>::pi * frequency
                                       * (double) i / rate;

                    auto envelope = 1.0;

                    if (i < fadeLength)
                        envelope = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi
                                                         * (double) i / (double) fadeLength);

                    samples[start + i] = (float) (amplitude * envelope * std::sin (phase));
                }
            }
        }

        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
                peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    // Steady-state gain applied to a sine, measured over the second half so the
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }
}

int main()
{
    //==========================================================================
    // Both gains at 0 dB is a bit-exact pass-through.
    {
        MyFirstTransientEQAudioProcessor processor;
        prepare (processor);

        auto buffer = makeBursts (1000.0, 0.5, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        {
            float maxDiff = 0.0f;
            int maxIndex = -1;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                {
                    const auto d = std::abs (buffer.getSample (ch, i) - reference.getSample (ch, i));
                    if (d > maxDiff) { maxDiff = d; maxIndex = i; }
                }
            std::fprintf (stderr, "DEBUG maxDiff=%g index=%d ref=%g out=%g\n",
                          (double) maxDiff, maxIndex,
                          maxIndex >= 0 ? (double) reference.getSample (0, maxIndex) : 0.0,
                          maxIndex >= 0 ? (double) buffer.getSample (0, maxIndex) : 0.0);
        }
        check (buffersMatch (reference, buffer, 0.0f),
               "0 dB transient / 0 dB tonal passes the input through bit-exactly");
    }

    //==========================================================================
    // Host bypass and the bypass parameter both leave the signal untouched.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::transient, 18.0f);
        setParameterValue (processor, ParamIDs::tonal, -18.0f);
        prepare (processor);

        // The 20 ms crossfade to dry has to finish before the comparison.
        auto warmup = makeBursts (1000.0, 0.1, 0.4f);
        processAll (processor, warmup, true);

        auto buffer = makeBursts (1000.0, 0.3, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (reference, buffer, 0.0f), "host bypass is bit-exact");

        MyFirstTransientEQAudioProcessor other;
        setParameterValue (other, ParamIDs::transient, 18.0f);
        setParameterValue (other, ParamIDs::bypass, 1.0f);
        prepare (other);

        auto parameterBuffer = makeBursts (1000.0, 0.3, 0.4f);
        const auto parameterReference = parameterBuffer;

        processAll (other, parameterBuffer);

        check (buffersMatch (parameterReference, parameterBuffer, 0.0f),
               "the bypass parameter is bit-exact");
    }

    //==========================================================================
    // A steady tone is tonal, so the tonal gain applies to it almost fully.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tonal, 12.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 9.0 && gain < 13.0, "a steady tone gets the tonal gain");
    }

    //==========================================================================
    // ... and the transient gain barely touches it, which is the whole point.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::transient, 12.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > -1.0 && gain < 1.5, "a steady tone is not lifted by the transient gain");
    }

    //==========================================================================
    // The attack of a burst is transient, so the transient gain lifts its peak.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::transient, 18.0f);
        prepare (processor);

        auto buffer = makeBursts (1000.0, 1.0, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        // Skip the first half so the 20 ms gain smoothing has settled.
        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto before = peakMagnitude (reference, start, length);
        const auto after  = peakMagnitude (buffer, start, length);

        check (after > before * 1.5f, "the transient gain lifts the attack of a burst");
        check (allFinite (buffer), "burst processing stays finite");
    }

    //==========================================================================
    // Killing the tonal part removes a sustained tone but keeps the attacks.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tonal, -24.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.0, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain < -18.0, "killing the tonal gain removes a sustained tone");
    }

    //==========================================================================
    // Split changes the balance: a slow detector reports more content as transient.
    {
        MyFirstTransientEQAudioProcessor lowSplit;
        setParameterValue (lowSplit, ParamIDs::split, 0.0f);
        prepare (lowSplit);

        auto lowBuffer = makeBursts (1000.0, 0.6, 0.4f);
        const auto lowAmount = peakTransientAmount (lowSplit, lowBuffer);

        MyFirstTransientEQAudioProcessor highSplit;
        setParameterValue (highSplit, ParamIDs::split, 100.0f);
        prepare (highSplit);

        auto highBuffer = makeBursts (1000.0, 0.6, 0.4f);
        const auto highAmount = peakTransientAmount (highSplit, highBuffer);

        check (highAmount > lowAmount, "a slower detector reports more transient content");
    }

    //==========================================================================
    // Mix at 0 % is a dry pass-through.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::transient, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeBursts (1000.0, 0.3, 0.4f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (reference, buffer, 0.0f), "mix 0 % is bit-exact dry");
    }

    //==========================================================================
    // Silence stays silent, mono works and both stay finite.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::transient, 24.0f);
        setParameterValue (processor, ParamIDs::tonal, -24.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");

        MyFirstTransientEQAudioProcessor mono;
        setParameterValue (mono, ParamIDs::transient, 12.0f);
        prepare (mono, sampleRate, 1);

        juce::AudioBuffer<float> monoBuffer (1, (int) sampleRate);
        fillWithSine (monoBuffer, 1000.0, sampleRate);
        monoBuffer.applyGain (0.25f);

        processAll (mono, monoBuffer);

        check (allFinite (monoBuffer) && monoBuffer.getMagnitude (0, 0, monoBuffer.getNumSamples()) > 0.0f,
               "mono input is processed");
    }

    //==========================================================================
    // The detector follows the session sample rate.
    {
        MyFirstTransientEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tonal, 6.0f);
        prepare (processor, 96000.0);

        auto buffer = makeSine (1000.0, 0.5, 0.25f, 96000.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 4.0 && gain < 7.5, "the tonal gain is the same at 96 kHz");
    }

    return report();
}
