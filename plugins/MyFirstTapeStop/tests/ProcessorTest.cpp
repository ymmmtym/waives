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

    void setParameterValue (MyFirstTapeStopAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTapeStopAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTapeStopAudioProcessor& processor,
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

    int zeroCrossings (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        int count = 0;
        auto previous = buffer.getSample (channel, start);

        for (int i = 1; i < length; ++i)
        {
            const auto current = buffer.getSample (channel, start + i);

            if ((previous <= 0.0f && current > 0.0f) || (previous >= 0.0f && current < 0.0f))
                ++count;

            previous = current;
        }

        return count;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = (double) buffer.getSample (channel, start + i);
                sum += value * value;
            }

        return std::sqrt (sum / (double) (length * buffer.getNumChannels()));
    }

    bool sliceMatches (const juce::AudioBuffer<float>& processed,
                       const juce::AudioBuffer<float>& reference,
                       int start, int length, float tolerance = 1.0e-6f)
    {
        for (int channel = 0; channel < processed.getNumChannels(); ++channel)
            for (int i = 0; i < length; ++i)
            {
                const auto value = processed.getSample (channel, start + i);
                const auto expected = reference.getSample (channel, start + i);

                if (! std::isfinite (value) || std::abs (value - expected) > tolerance)
                    return false;
            }

        return true;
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
}

int main()
{
    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.25);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "with Stop off the output is the input, sample for sample");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSine (440.0, 0.25);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference),
               "host bypass is a bit-exact passthrough");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.25);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the Bypass parameter is a bit-exact passthrough");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::stop, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        juce::AudioBuffer<float> reference (buffer);

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "Stop does nothing while the plugin is bypassed");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.25);
        juce::AudioBuffer<float> reference (buffer);
        reference.applyGain (juce::Decibels::decibelsToGain (6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "the Output trim scales the whole signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 1000.0f);
        prepare (processor);
        setParameterValue (processor, ParamIDs::stop, 1.0f);

        auto buffer = makeSine (1000.0, 1.0);
        processAll (processor, buffer);

        // 1 kHz at full speed is ~40 crossings in 20 ms. Half a second into a
        // one-second ramp the speed is well below half, so the count must drop.
        const auto early = zeroCrossings (buffer, 0, (int) (sampleRate * 0.02), (int) (sampleRate * 0.02));
        const auto late  = zeroCrossings (buffer, 0, (int) (sampleRate * 0.70), (int) (sampleRate * 0.02));

        check (early > 30, "the first window still plays at close to the input pitch");
        check (late * 2 < early, "the read head slows the material down while stopping");
        check (isFinite (buffer), "a full stop keeps every sample finite");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 200.0f);
        prepare (processor);
        setParameterValue (processor, ParamIDs::stop, 1.0f);

        auto buffer = makeSine (440.0, 1.0);
        processAll (processor, buffer);

        const auto tailRms = rms (buffer, (int) (sampleRate * 0.85), (int) (sampleRate * 0.1));

        check (tailRms < 1.0e-6, "once the tape has stopped the output is silent");
    }

    //--------------------------------------------------------------------------
    {
        // A short stop must be silent at a point where a long stop is still
        // audible, which proves the Time parameter reaches the ramp.
        MyFirstTapeStopAudioProcessor shortStop;
        setParameterValue (shortStop, ParamIDs::time, 200.0f);
        prepare (shortStop);
        setParameterValue (shortStop, ParamIDs::stop, 1.0f);

        MyFirstTapeStopAudioProcessor longStop;
        setParameterValue (longStop, ParamIDs::time, 2000.0f);
        prepare (longStop);
        setParameterValue (longStop, ParamIDs::stop, 1.0f);

        auto shortBuffer = makeSine (440.0, 0.4);
        auto longBuffer  = makeSine (440.0, 0.4);

        processAll (shortStop, shortBuffer);
        processAll (longStop, longBuffer);

        const auto shortRms = rms (shortBuffer, (int) (sampleRate * 0.35), (int) (sampleRate * 0.04));
        const auto longRms  = rms (longBuffer, (int) (sampleRate * 0.35), (int) (sampleRate * 0.04));

        check (shortRms < 1.0e-6 && longRms > 0.01,
               "Time controls how far the tape has slowed by a given moment");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 300.0f);
        prepare (processor);
        setParameterValue (processor, ParamIDs::stop, 1.0f);

        auto stopped = makeSine (440.0, 0.5);
        processAll (processor, stopped);

        check (rms (stopped, (int) (sampleRate * 0.45), (int) (sampleRate * 0.04)) < 1.0e-6,
               "the stop completes before the release test starts");

        setParameterValue (processor, ParamIDs::stop, 0.0f);

        auto live = makeSine (330.0, 1.0);
        juce::AudioBuffer<float> reference (live);
        processAll (processor, live);

        const auto tailStart = (int) (sampleRate * 0.9);
        const auto tailLength = (int) (sampleRate * 0.09);

        check (sliceMatches (live, reference, tailStart, tailLength),
               "releasing Stop spins back up and returns to the live input");
        check (isFinite (live), "the spin-up keeps every sample finite");
    }

    //--------------------------------------------------------------------------
    {
        // Releasing before the tape has fully stopped must also spin back up.
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 1000.0f);
        prepare (processor);
        setParameterValue (processor, ParamIDs::stop, 1.0f);

        auto stopping = makeSine (440.0, 0.3);
        processAll (processor, stopping);

        setParameterValue (processor, ParamIDs::stop, 0.0f);

        auto live = makeSine (440.0, 1.5);
        juce::AudioBuffer<float> reference (live);
        processAll (processor, live);

        const auto tailStart = (int) (sampleRate * 1.4);
        const auto tailLength = (int) (sampleRate * 0.09);

        check (sliceMatches (live, reference, tailStart, tailLength),
               "releasing mid-ramp spins back up and returns to the live input");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 250.0f);
        setParameterValue (processor, ParamIDs::curve, 100.0f);
        prepare (processor);
        setParameterValue (processor, ParamIDs::stop, 1.0f);

        // A loud square wave is the worst case for the interpolating tap.
        juce::AudioBuffer<float> square (2, (int) (sampleRate * 1.0));

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 12) % 2 == 0 ? 0.9f : -0.9f;
        }

        processAll (processor, square);

        check (isFinite (square), "a loud square wave stays finite through a stop");
        check (square.getMagnitude (0, square.getNumSamples()) <= 1.0f,
               "the stop never boosts the signal above the input");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 1234.0f);
        setParameterValue (processor, ParamIDs::curve, 25.0f);
        setParameterValue (processor, ParamIDs::output, -4.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTapeStopAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* timeParameter = restored.getValueTreeState().getParameter (ParamIDs::time);
        auto* curveParameter = restored.getValueTreeState().getParameter (ParamIDs::curve);
        auto* outputParameter = restored.getValueTreeState().getParameter (ParamIDs::output);

        check (std::abs (timeParameter->convertFrom0to1 (timeParameter->getValue()) - 1234.0f) < 0.5f
                   && std::abs (curveParameter->convertFrom0to1 (curveParameter->getValue()) - 25.0f) < 0.05f
                   && std::abs (outputParameter->convertFrom0to1 (outputParameter->getValue()) + 4.5f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;

        auto* timeParameter = processor.getValueTreeState().getParameter (ParamIDs::time);
        auto* curveParameter = processor.getValueTreeState().getParameter (ParamIDs::curve);

        const auto timeText = timeParameter->getText (timeParameter->convertTo0to1 (800.0f), 16);
        const auto curveText = curveParameter->getText (curveParameter->convertTo0to1 (25.0f), 16);

        check (timeText.contains ("ms")
                   && std::abs (timeParameter->convertFrom0to1 (timeParameter->getValueForText (timeText)) - 800.0f) < 0.5f,
               "the Time label round-trips through its display string");
        check (curveText.contains ("%")
                   && std::abs (curveParameter->convertFrom0to1 (curveParameter->getValueForText (curveText)) - 25.0f) < 0.05f,
               "the Curve label round-trips through its display string");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeStopAudioProcessor processor;

        check (processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::mono(),
                                                             juce::AudioChannelSet::mono()))
                   && processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                                     juce::AudioChannelSet::stereo())),
               "mono and stereo layouts are supported");

        check (! processor.isBusesLayoutSupported (makeLayout (juce::AudioChannelSet::stereo(),
                                                               juce::AudioChannelSet::mono())),
               "mismatched input and output layouts are rejected");
    }

    return report();
}
