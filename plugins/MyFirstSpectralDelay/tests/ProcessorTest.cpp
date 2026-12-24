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
    constexpr int latency = MyFirstSpectralDelayAudioProcessor::latencySamples;

    void setParameterValue (MyFirstSpectralDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpectralDelayAudioProcessor& processor, int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpectralDelayAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds,
                                       float amplitude = 0.5f, int numChannels = 2)
    {
        juce::AudioBuffer<float> buffer (numChannels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    /** Index of the largest absolute sample, which is where an impulse comes out. */
    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        int index = 0;
        float peak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto magnitude = std::abs (buffer.getSample (channel, i));

            if (magnitude > peak)
            {
                peak = magnitude;
                index = i;
            }
        }

        return index;
    }

    bool isFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    /** Runs silence through the processor first so the 20 ms mix ramp has
        finished and the dry path is empty before the real signal arrives. */
    void settle (MyFirstSpectralDelayAudioProcessor& processor)
    {
        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.2));
        silence.clear();
        processAll (processor, silence);
    }
}

int main()
{
    //==========================================================================
    // Host bypass: the output has to be the input delayed by the reported
    // latency, so the host's compensation lines the two up exactly.
    {
        MyFirstSpectralDelayAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto input = makeSine (1000.0, 0.5);
        auto output = input;

        processAll (processor, output, true);

        float worst = 0.0f;

        for (int i = latency + 1; i < output.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (output.getSample (0, i)
                                                 - input.getSample (0, i - latency)));

        check (worst < 1.0e-6f, "host bypass is the dry input delayed by the latency");
        check (processor.getLatencySamples() == latency, "latency is reported as fftSize - 1");
    }

    //==========================================================================
    // Parameter bypass takes the same path.
    {
        MyFirstSpectralDelayAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto input = makeSine (1000.0, 0.5);
        auto output = input;

        processAll (processor, output);

        float worst = 0.0f;

        for (int i = latency + 1; i < output.getNumSamples(); ++i)
            worst = juce::jmax (worst, std::abs (output.getSample (0, i)
                                                 - input.getSample (0, i - latency)));

        check (worst < 1.0e-6f, "bypass parameter is the dry input delayed by the latency");
    }

    //==========================================================================
    // DELAY moves the echo: 250 ms has to come out 200 ms after 50 ms.
    {
        const auto peakAt = [] (float delayMs)
        {
            MyFirstSpectralDelayAudioProcessor processor;
            prepare (processor);

            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::delay, delayMs);
            setParameterValue (processor, ParamIDs::spread, 0.0f);
            setParameterValue (processor, ParamIDs::feedback, 0.0f);

            settle (processor);

            juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 1.0));
            buffer.clear();
            buffer.setSample (0, 0, 0.5f);
            buffer.setSample (1, 0, 0.5f);

            processAll (processor, buffer);

            return peakIndex (buffer, 0);
        };

        const auto shortPeak = peakAt (50.0f);
        const auto longPeak = peakAt (250.0f);

        check (shortPeak > latency + (int) (0.05 * sampleRate) - blockSize,
               "a 50 ms delay arrives after the latency plus 50 ms");
        check (std::abs ((longPeak - shortPeak) - (int) (0.2 * sampleRate)) < (int) (0.01 * sampleRate),
               "DELAY of 250 ms echoes 200 ms after DELAY of 50 ms");
    }

    //==========================================================================
    // The wet path alone passes the signal: a 1 kHz tone comes out at roughly
    // the input level.
    {
        MyFirstSpectralDelayAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::delay, 100.0f);
        setParameterValue (processor, ParamIDs::spread, 0.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 0.0f);

        settle (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        processAll (processor, buffer);

        const auto level = buffer.getRMSLevel (0, (int) (sampleRate * 0.2),
                                               (int) (sampleRate * 0.2));

        check (level > 0.25f && level < 0.45f, "wet output keeps the input level");
        check (isFinite (buffer), "wet output stays finite");
    }

    //==========================================================================
    // Feedback recirculates the spectrum without running away.
    {
        MyFirstSpectralDelayAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::delay, 80.0f);
        setParameterValue (processor, ParamIDs::spread, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 85.0f);
        setParameterValue (processor, ParamIDs::tone, 60.0f);

        settle (processor);

        auto buffer = makeSine (440.0, 3.0, 0.5f);
        processAll (processor, buffer);

        check (isFinite (buffer), "maximum feedback stays finite");
        check (peakMagnitude (buffer) < 8.0f, "maximum feedback does not run away");
    }

    //==========================================================================
    // SPREAD tilts the delay times: at +100 % the low bins come back before the
    // high bins, so a low tone arrives earlier than a high tone.
    {
        const auto arrivalFor = [] (double frequency)
        {
            MyFirstSpectralDelayAudioProcessor processor;
            prepare (processor);

            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::delay, 200.0f);
            setParameterValue (processor, ParamIDs::spread, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, 0.0f);

            settle (processor);

            auto buffer = makeSine (frequency, 1.0, 0.5f);
            processAll (processor, buffer);

            const auto threshold = 0.1f;

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (std::abs (buffer.getSample (0, i)) > threshold)
                    return i;

            return buffer.getNumSamples();
        };

        check (arrivalFor (200.0) < arrivalFor (6000.0),
               "positive SPREAD delays high bins longer than low bins");
    }

    //==========================================================================
    // Mono in / mono out is supported.
    {
        MyFirstSpectralDelayAudioProcessor processor;
        prepare (processor, 1);

        setParameterValue (processor, ParamIDs::mix, 100.0f);

        auto buffer = makeSine (500.0, 0.3, 0.5f, 1);
        processAll (processor, buffer);

        check (isFinite (buffer), "mono layout processes without blowing up");
    }

    return waives::test::failureCount();
}
