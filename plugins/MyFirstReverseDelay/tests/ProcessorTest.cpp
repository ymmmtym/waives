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

    // 100 ms at 48 kHz. The tap walks from one sample to two periods behind
    // the write head, so the previous period is replayed in reverse.
    constexpr int period = 4800;

    void setParameterValue (MyFirstReverseDelayAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstReverseDelayAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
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

    juce::AudioBuffer<float> makeImpulse (int lengthSamples, int index)
    {
        juce::AudioBuffer<float> buffer (2, lengthSamples);
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, index, 1.0f);

        return buffer;
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        int index = start;
        float peak = 0.0f;

        for (int i = start; i < start + length; ++i)
        {
            const auto magnitude = std::abs (buffer.getSample (0, i));

            if (magnitude > peak)
            {
                peak = magnitude;
                index = i;
            }
        }

        return index;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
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
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, period * 2);
        silence.clear();
        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // The first period has nothing behind it yet, so a fully wet output
        // must stay silent until the first reversed window starts.
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (period * 3, 10);
        processAll (processor, buffer);

        check (peakMagnitude (buffer) > 0.0f, "the impulse comes back at all");

        float firstPeriodPeak = 0.0f;

        for (int i = 0; i < period; ++i)
            firstPeriodPeak = juce::jmax (firstPeriodPeak, std::abs (buffer.getSample (0, i)));

        check (firstPeriodPeak < 1.0e-6f,
               "the first period is silent: there is no audio behind the tap yet");
    }

    //--------------------------------------------------------------------------
    {
        // An impulse at 2300 in the first period is read at 2 * period - 2301,
        // and an impulse at 2400 at 2 * period - 2401. Later input is heard
        // earlier, which is what "reverse" means.
        const auto peakFor = [] (int impulseIndex)
        {
            MyFirstReverseDelayAudioProcessor processor;
            setParameterValue (processor, ParamIDs::time, 100.0f);
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, 0.0f);
            prepare (processor);

            auto buffer = makeImpulse (period * 3, impulseIndex);
            processAll (processor, buffer);

            return peakIndex (buffer, period, period);
        };

        const auto earlyInputPeak = peakFor (2300);
        const auto lateInputPeak  = peakFor (2400);

        check (std::abs (earlyInputPeak - (2 * period - 2301)) <= 2,
               "the earlier impulse is read back 2 * period - 2301");
        check (std::abs (lateInputPeak - (2 * period - 2401)) <= 2,
               "the later impulse is read back 2 * period - 2401");
        check (lateInputPeak < earlyInputPeak,
               "the later input sample comes out earlier: the window is reversed");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 9.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize * 4);
        fillWithSine (buffer);

        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "a 0 % mix is an exact pass-through whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        // The wet mix is still at its default: let the fade to dry complete.
        juce::AudioBuffer<float> settling (2, blockSize * 4);
        settling.clear();
        processAll (processor, settling, true);

        juce::AudioBuffer<float> buffer (2, blockSize * 4);
        fillWithSine (buffer);

        auto reference = buffer;
        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 70.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeImpulse (period * 6, 2300);
        processAll (processor, buffer);

        const auto second = rms (buffer, period, period);
        const auto third  = rms (buffer, period * 2, period);

        check (second > 0.0 && third > 0.0,
               "feedback makes the reversed window repeat");
        check (third < second,
               "each feedback repeat is quieter than the one before it");
        check (isFinite (buffer), "70 % feedback stays finite");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 70.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::damping, 100.0f);
        prepare (processor);

        // A bright signal loses more energy per repeat when damping is closed.
        // A burst, not a continuous tone: the dry input is always written to
        // the delay line, so only the silence after the burst leaves the
        // feedback path as the sole source of the later repeats.
        juce::AudioBuffer<float> buffer (2, period * 4);
        fillWithSine (buffer, 8000.0, sampleRate);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.clear (channel, period, buffer.getNumSamples() - period);

        processAll (processor, buffer);

        const auto dampedTail = rms (buffer, period * 2, period);

        MyFirstReverseDelayAudioProcessor openProcessor;
        setParameterValue (openProcessor, ParamIDs::time, 100.0f);
        setParameterValue (openProcessor, ParamIDs::feedback, 70.0f);
        setParameterValue (openProcessor, ParamIDs::mix, 100.0f);
        setParameterValue (openProcessor, ParamIDs::damping, 0.0f);
        prepare (openProcessor);

        juce::AudioBuffer<float> openBuffer (2, period * 4);
        fillWithSine (openBuffer, 8000.0, sampleRate);

        for (int channel = 0; channel < openBuffer.getNumChannels(); ++channel)
            openBuffer.clear (channel, period, openBuffer.getNumSamples() - period);

        processAll (openProcessor, openBuffer);

        const auto openTail = rms (openBuffer, period * 2, period);

        check (openTail > dampedTail * 1.5,
               "damping darkens the repeats instead of letting them ring on");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::damping, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::time, 10.0f);
        prepare (processor);

        // The shortest period with the most feedback is the worst case for the
        // delay line and the feedback path.
        juce::AudioBuffer<float> square (2, blockSize * 40);

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 12) % 2 == 0 ? 0.9f : -0.9f;
        }

        processAll (processor, square);

        check (isFinite (square), "an extreme square wave keeps every sample finite");
        check (peakMagnitude (square) < 8.0f, "an extreme square wave does not run away");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstReverseDelayAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::time, 250.0f);
        setParameterValue (processor, ParamIDs::feedback, 60.0f);
        setParameterValue (processor, ParamIDs::damping, 75.0f);
        setParameterValue (processor, ParamIDs::mix, 55.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstReverseDelayAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* time = restored.getValueTreeState().getParameter (ParamIDs::time);
        auto* mix  = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (time->convertFrom0to1 (time->getValue()) - 250.0f) < 0.5f
                   && std::abs (mix->convertFrom0to1 (mix->getValue()) - 55.0f) < 0.1f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
