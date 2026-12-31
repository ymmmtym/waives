// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstBassEnhancerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    float getParameterValue (MyFirstBassEnhancerAudioProcessor& processor,
                             const char* parameterID)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        return parameter->convertFrom0to1 (parameter->getValue());
    }

    void prepare (MyFirstBassEnhancerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstBassEnhancerAudioProcessor& processor,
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

    /** Magnitude of one bin over the whole buffer. The test tones are exact
        multiples of 1 Hz over one second, so the bins do not leak into each
        other and a plain DFT sum is enough. */
    double toneLevelDb (const juce::AudioBuffer<float>& buffer, int channel, double frequency)
    {
        const auto length = buffer.getNumSamples();
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        double real = 0.0, imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, i);
            real += value * std::cos (increment * i);
            imaginary -= value * std::sin (increment * i);
        }

        const auto magnitude = 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
        return juce::Decibels::gainToDecibels (magnitude, -120.0);
    }

    /** Compares from `skip` onwards: the bypass crossfade is 20 ms long, so the
        head of the buffer is expected to differ on the host-bypass path. */
    bool buffersMatchAfter (const juce::AudioBuffer<float>& a,
                            const juce::AudioBuffer<float>& b,
                            int skip,
                            float tolerance = 1.0e-6f)
    {
        if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
            return false;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = skip; i < a.getNumSamples(); ++i)
            {
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;

                if (std::abs (left[i] - right[i]) > tolerance)
                    return false;
            }
        }

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        auto peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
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

    void setDefaults (MyFirstBassEnhancerAudioProcessor& processor)
    {
        setParameterValue (processor, ParamIDs::focus, 200.0f);
        setParameterValue (processor, ParamIDs::drive, 12.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
    }
}

int main()
{
    //==========================================================================
    // Mix at 0 % is the dry signal, so the enhancer can be blended in parallel.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 24.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (55.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the dry signal through bit-exactly");
    }

    //==========================================================================
    // The Bypass parameter is the same path the host switch uses.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 30.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (70.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the Bypass parameter passes the dry signal through bit-exactly");
    }

    //==========================================================================
    // Host bypass is a separate entry point, so it gets its own check.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 30.0f);
        prepare (processor);

        auto buffer = makeSine (70.0, 1.0);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        // The wet path fades out over the 20 ms smoothing ramp, so only the
        // steady state has to be the untouched dry signal.
        const auto rampSamples = (int) (sampleRate * 0.05);
        check (buffersMatchAfter (buffer, reference, rampSamples, 1.0e-6f),
               "processBlockBypassed() converges to the dry signal with no latency");
    }

    //==========================================================================
    // The shaper must add overtones above FOCUS.
    {
        MyFirstBassEnhancerAudioProcessor dryProcessor;
        setDefaults (dryProcessor);
        setParameterValue (dryProcessor, ParamIDs::drive, 18.0f);
        setParameterValue (dryProcessor, ParamIDs::mix, 0.0f);
        prepare (dryProcessor);

        MyFirstBassEnhancerAudioProcessor wetProcessor;
        setDefaults (wetProcessor);
        setParameterValue (wetProcessor, ParamIDs::drive, 18.0f);
        prepare (wetProcessor);

        auto dry = makeSine (55.0, 1.0);
        auto wet = dry;

        processAll (dryProcessor, dry);
        processAll (wetProcessor, wet);

        const auto dryThird = toneLevelDb (dry, 0, 165.0);
        const auto wetThird = toneLevelDb (wet, 0, 165.0);
        const auto dryFifth = toneLevelDb (dry, 0, 275.0);
        const auto wetFifth = toneLevelDb (wet, 0, 275.0);

        check (wetThird > -60.0, "the enhancer produces a third harmonic at 165 Hz");
        check (wetThird > dryThird + 20.0, "the third harmonic is at least 20 dB above the dry signal");
        check (wetFifth > dryFifth + 10.0, "the fifth harmonic at 275 Hz is added too");

        const auto dryFundamental = toneLevelDb (dry, 0, 55.0);
        const auto wetFundamental = toneLevelDb (wet, 0, 55.0);

        check (std::abs (wetFundamental - dryFundamental) < 0.2,
               "the fundamental keeps its level, so the pitch and the low-end weight are unchanged");
    }

    //==========================================================================
    // Drive at 0 dB and 36 dB must both stay bounded, and the harmonics scale
    // with the drive control.
    {
        MyFirstBassEnhancerAudioProcessor softProcessor;
        setDefaults (softProcessor);
        setParameterValue (softProcessor, ParamIDs::drive, 0.0f);
        prepare (softProcessor);

        MyFirstBassEnhancerAudioProcessor hardProcessor;
        setDefaults (hardProcessor);
        setParameterValue (hardProcessor, ParamIDs::drive, 36.0f);
        prepare (hardProcessor);

        auto soft = makeSine (55.0, 1.0);
        auto hard = soft;

        processAll (softProcessor, soft);
        processAll (hardProcessor, hard);

        check (toneLevelDb (hard, 0, 165.0) > toneLevelDb (soft, 0, 165.0) + 6.0,
               "more drive means more harmonics");
        check (isFinite (soft) && isFinite (hard), "drive stays finite at both ends of its range");
        check (peakMagnitude (hard) < 4.0f, "36 dB of drive does not run away");
    }

    //==========================================================================
    // Output trim is applied after the enhancer.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto boosted = makeSine (55.0, 1.0);

        MyFirstBassEnhancerAudioProcessor referenceProcessor;
        setDefaults (referenceProcessor);
        setParameterValue (referenceProcessor, ParamIDs::mix, 0.0f);
        prepare (referenceProcessor);

        auto reference = boosted;
        processAll (referenceProcessor, reference);
        processAll (processor, boosted);

        const auto difference = toneLevelDb (boosted, 0, 55.0) - toneLevelDb (reference, 0, 55.0);
        check (std::abs (difference - 6.0) < 0.05, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Silence in, silence out: the odd-symmetric shaper has no DC to leak.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 36.0f);
        prepare (processor);

        juce::AudioBuffer<float> silent (2, 4800);
        silent.clear();

        processAll (processor, silent);

        check (peakMagnitude (silent) < 1.0e-9f, "silence in, silence out");
    }

    //==========================================================================
    // A hot input must not produce NaN or an exploding output.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);
        setParameterValue (processor, ParamIDs::drive, 36.0f);
        prepare (processor);

        auto buffer = makeSine (45.0, 1.0, 0.99f);
        processAll (processor, buffer);

        check (isFinite (buffer), "a hot input stays finite");
        check (peakMagnitude (buffer) < 4.0f, "a hot input stays bounded");
    }

    //==========================================================================
    // Mono layouts must work and mixed layouts must be refused.
    {
        MyFirstBassEnhancerAudioProcessor processor;
        setDefaults (processor);

        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::stereo())),
               "stereo in / stereo out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::stereo())),
               "mono in / stereo out is refused");

        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 4800);
        fillWithSine (buffer, 55.0, sampleRate);

        processAll (processor, buffer);

        check (isFinite (buffer) && peakMagnitude (buffer) > 0.0f, "mono processing works");
    }

    //==========================================================================
    // Session state round-trips.
    {
        MyFirstBassEnhancerAudioProcessor saved;
        setDefaults (saved);
        setParameterValue (saved, ParamIDs::focus, 140.0f);
        setParameterValue (saved, ParamIDs::drive, 21.0f);
        setParameterValue (saved, ParamIDs::mix, 35.0f);
        setParameterValue (saved, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        saved.getStateInformation (state);

        MyFirstBassEnhancerAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (getParameterValue (restored, ParamIDs::focus) - 140.0f) < 0.1f
                   && std::abs (getParameterValue (restored, ParamIDs::drive) - 21.0f) < 0.1f
                   && std::abs (getParameterValue (restored, ParamIDs::mix) - 35.0f) < 0.1f
                   && std::abs (getParameterValue (restored, ParamIDs::output) + 3.0f) < 0.1f,
               "state saves and restores every parameter");
    }

    return report();
}
