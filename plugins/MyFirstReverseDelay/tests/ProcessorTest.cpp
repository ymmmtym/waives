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

    // 100 ms window: N = 4800 samples at 48 kHz.
    constexpr float shortTimeMs = 100.0f;
    constexpr int window = 4800;

    void setParameterValue (MyFirstReverseDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void setBoolParameter (MyFirstReverseDelayAudioProcessor& processor,
                           const char* parameterID,
                           bool value)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (value ? 1.0f : 0.0f);
    }

    void prepare (MyFirstReverseDelayAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstReverseDelayAudioProcessor& processor,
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

    float peakAbs (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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
}

int main()
{
    //==========================================================================
    {
        // The dry path must be untouched when the mix is at zero, otherwise the
        // plugin cannot be used as an insert without a level change.
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::feedback, 60.0f);
        setParameterValue (processor, ParamIDs::time, shortTimeMs);
        prepare (processor);

        juce::AudioBuffer<float> dry (2, window);
        fillWithSine (dry);

        juce::AudioBuffer<float> processed (dry);
        processAll (processor, processed);

        check (buffersMatch (dry, processed), "mix at zero passes the input through untouched");
    }

    //==========================================================================
    {
        // Host bypass and the bypass parameter are separate code paths, so both
        // are exercised. A reverse delay has no latency, so the dry signal is
        // already aligned.
        MyFirstReverseDelayAudioProcessor parameterBypass;
        setParameterValue (parameterBypass, ParamIDs::time, shortTimeMs);
        setBoolParameter (parameterBypass, ParamIDs::bypass, true);
        prepare (parameterBypass);

        juce::AudioBuffer<float> dry (2, window);
        fillWithSine (dry);

        juce::AudioBuffer<float> processed (dry);
        processAll (parameterBypass, processed);
        check (buffersMatch (dry, processed), "bypass parameter passes the input through");

        MyFirstReverseDelayAudioProcessor hostBypass;
        setParameterValue (hostBypass, ParamIDs::time, shortTimeMs);
        setParameterValue (hostBypass, ParamIDs::mix, 100.0f);
        prepare (hostBypass);

        // Let the mix settle at 100 % first, so the bypass check also proves
        // that the host path overrides a fully wet setting.
        juce::AudioBuffer<float> warmup (2, blockSize);
        fillWithSine (warmup);
        processAll (hostBypass, warmup);

        juce::AudioBuffer<float> hostProcessed (dry);
        processAll (hostBypass, hostProcessed, true);

        bool hostBypassMatches = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 1000; i < window; ++i)
                if (std::abs (dry.getSample (channel, i) - hostProcessed.getSample (channel, i)) > 1.0e-6f)
                    hostBypassMatches = false;

        check (hostBypassMatches, "processBlockBypassed passes the input through");
    }

    //==========================================================================
    {
        // A reversed tap cannot read anything newer than one window, so an
        // impulse at N/2 must stay silent until at least one full window has
        // been written, then appear.
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, shortTimeMs);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 3 * window);
        buffer.clear();
        buffer.setSample (0, window / 2, 1.0f);
        buffer.setSample (1, window / 2, 1.0f);

        processAll (processor, buffer);

        check (peakAbs (buffer, 0, 0, 2 * window) < 1.0e-6f,
               "no reversed output before one full window");
        check (peakAbs (buffer, 0, 2 * window, window) > 0.1f,
               "the impulse comes back after the window");
        check (allFinite (buffer), "the reversed signal is finite");
    }

    //==========================================================================
    {
        // Reverse playback: a ramp that only occupies [N, 2N) is read backwards
        // once the sweep reaches it. In the second half of that window the
        // crossfade gain falls with the ramp, so the output must strictly
        // decrease.
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, shortTimeMs);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 4 * window);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i,
                                  i >= window && i < 2 * window
                                      ? (float) (i - window) / (float) window
                                      : 0.0f);

        processAll (processor, buffer);

        const auto start = 3 * window + window / 2 + 10;
        const auto end = 3 * window + 3 * window / 4;

        bool decreasing = true;
        float previous = buffer.getSample (0, start);

        for (int i = start + 1; i <= end; ++i)
        {
            const auto current = buffer.getSample (0, i);

            if (current >= previous)
                decreasing = false;

            previous = current;
        }

        check (buffer.getSample (0, start) > 0.3f, "the ramp reaches the reversed output");
        check (decreasing, "the reversed ramp descends sample by sample");
    }

    //==========================================================================
    {
        // Feedback has to keep the reversed material circulating after the dry
        // input has stopped; without it the tail is over once the buffer is.
        auto tailPeak = [] (float feedbackPercent)
        {
            MyFirstReverseDelayAudioProcessor processor;
            setParameterValue (processor, ParamIDs::time, shortTimeMs);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, feedbackPercent);
            setParameterValue (processor, ParamIDs::spread, 0.0f);
            prepare (processor);

            juce::AudioBuffer<float> buffer (2, 6 * window);
            buffer.clear();
            buffer.setSample (0, window / 2, 1.0f);
            buffer.setSample (1, window / 2, 1.0f);

            processAll (processor, buffer);

            return peakAbs (buffer, 0, 4 * window, 2 * window);
        };

        const auto withoutFeedback = tailPeak (0.0f);
        const auto withFeedback = tailPeak (80.0f);

        check (withFeedback > 1.0e-4f, "feedback keeps a tail");
        check (withFeedback > 10.0f * withoutFeedback,
               "feedback lengthens the tail compared with no feedback");
    }

    //==========================================================================
    {
        // Spread offsets the right channel's window, which decorrelates an
        // otherwise identical stereo input. At zero both sides must match.
        auto channelDifference = [] (float spreadPercent)
        {
            MyFirstReverseDelayAudioProcessor processor;
            setParameterValue (processor, ParamIDs::time, shortTimeMs);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, 30.0f);
            setParameterValue (processor, ParamIDs::spread, spreadPercent);
            prepare (processor);

            // A chirp makes the two windows distinguishable; a steady tone is
            // almost identical whichever segment is reversed.
            juce::AudioBuffer<float> buffer (2, 3 * window);
            double phase = 0.0;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                const auto seconds = (double) i / sampleRate;
                phase += 2.0 * juce::MathConstants<double>::pi
                         * (200.0 + 6000.0 * seconds / 0.3) / sampleRate;
                const auto value = (float) std::sin (phase);

                buffer.setSample (0, i, value);
                buffer.setSample (1, i, value);
            }

            processAll (processor, buffer);

            float difference = 0.0f;

            for (int i = 2 * window; i < 3 * window; ++i)
                difference = juce::jmax (difference,
                                         std::abs (buffer.getSample (0, i)
                                                   - buffer.getSample (1, i)));

            return difference;
        };

        const auto zeroSpread = channelDifference (0.0f);
        const auto fullSpread = channelDifference (100.0f);
        std::printf ("spread differences: %.6f / %.6f\n", zeroSpread, fullSpread);
        check (zeroSpread < 1.0e-6f, "no spread keeps the channels identical");
        check (fullSpread > 0.01f, "spread decorrelates the channels");
    }

    //==========================================================================
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 500.0f);
        setParameterValue (processor, ParamIDs::feedback, 55.0f);
        setParameterValue (processor, ParamIDs::mix, 20.0f);
        setParameterValue (processor, ParamIDs::spread, 30.0f);
        setBoolParameter (processor, ParamIDs::bypass, true);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstReverseDelayAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto value = [&restored] (const char* parameterID)
        {
            return restored.getValueTreeState().getRawParameterValue (parameterID)->load();
        };

        check (std::abs (value (ParamIDs::time) - 500.0f) < 0.1f
                   && std::abs (value (ParamIDs::feedback) - 55.0f) < 0.1f
                   && std::abs (value (ParamIDs::mix) - 20.0f) < 0.1f
                   && std::abs (value (ParamIDs::spread) - 30.0f) < 0.1f
                   && value (ParamIDs::bypass) > 0.5f,
               "state round-trips through get/setStateInformation");
    }

    //==========================================================================
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, shortTimeMs);
        setParameterValue (processor, ParamIDs::mix, 50.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 2 * window);
        fillWithSine (buffer, 220.0, sampleRate);

        processAll (processor, buffer);

        check (allFinite (buffer) && peakAbs (buffer, 0, window, window) > 0.01f,
               "mono layouts process a reversed signal");
    }

    return report();
}
