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

    // baseDelayMs in PluginProcessor.cpp: the first echo lands here when the
    // LFO depth is zero.
    constexpr int expectedDelaySamples = 576;   // 12 ms at 48 kHz

    void setParameterValue (MyFirstChorusAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstChorusAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstChorusAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int lengthSamples)
    {
        juce::AudioBuffer<float> buffer (2, lengthSamples);
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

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

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        // Mix is set before prepareToPlay so the smoother starts at its target
        // and the pass-through can be compared exactly.
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so 0.9999 Hz must not print as "1000 mHz".
    {
        MyFirstChorusAudioProcessor processor;
        auto* rate = processor.getValueTreeState().getParameter (ParamIDs::rate);

        for (const auto value : { 0.05f, 0.6f, 0.9994f, 0.9995f, 0.9999f, 4.0f, 8.0f })
        {
            const auto first = rate->getText (rate->convertTo0to1 (value), 32);
            const auto back = rate->convertFrom0to1 (rate->getValueForText (first));
            const auto second = rate->getText (rate->convertTo0to1 (back), 32);
            const auto message = "rate text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
        }

        check (rate->getText (rate->convertTo0to1 (0.05f), 32).contains ("mHz"),
               "a sub-hertz rate is shown in millihertz");
    }

    //--------------------------------------------------------------------------
    // Output trims the effect, so a fully wet signal follows it while the dry
    // side stays at unity.
    {
        const auto wetRms = [] (float outputDb)
        {
            MyFirstChorusAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::depth, 0.0f);
            setParameterValue (processor, ParamIDs::output, outputDb);
            prepare (processor);

            auto buffer = makeSine (1000.0, 0.200);
            processAll (processor, buffer);

            return rms (buffer, 0, buffer.getNumSamples());
        };

        const auto unity = wetRms (0.0f);
        const auto trimmed = wetRms (-6.0f);
        const auto differenceDb = juce::Decibels::gainToDecibels ((float) (trimmed / unity));

        check (std::abs (differenceDb + 6.0f) < 0.1f,
               "output gain trims a fully wet signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // The wet mix is still at its default: let the fade to dry complete.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // Depth 0 keeps the tap at the base delay, so an impulse comes back
        // exactly 12 ms later.
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeImpulse (4000);
        processAll (processor, buffer);

        const auto index = peakIndex (buffer, 0);

        check (std::abs (index - expectedDelaySamples) <= 2,
               "with no depth the impulse returns after the 12 ms base delay");
    }

    //--------------------------------------------------------------------------
    {
        // The right channel's LFO is a quarter cycle behind, so identical input
        // on both channels must produce different output.
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.500);
        processAll (processor, buffer);

        float maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference > 1.0e-3f,
               "the quadrature LFOs make the two channels differ from identical input");
        check (isFinite (buffer), "a fully modulated chorus stays finite");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 0.0f);
        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeImpulse (blockSize * 30);
        processAll (processor, buffer);

        // Repeats arrive every 12 ms and lose 10 % of their level each time,
        // so a later window must be quieter than an earlier one.
        const auto early = rms (buffer, (int) (sampleRate * 0.010), (int) (sampleRate * 0.020));
        const auto late = rms (buffer, (int) (sampleRate * 0.250), (int) (sampleRate * 0.020));

        check (early > 0.0 && late < early * 0.5,
               "feedback repeats decay instead of building up");
        check (isFinite (buffer), "90 % feedback stays finite");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstChorusAudioProcessor processor;
        setParameterValue (processor, ParamIDs::feedback, 90.0f);
        setParameterValue (processor, ParamIDs::depth, 100.0f);
        prepare (processor);

        // A loud square wave at the top of the feedback range is the worst case
        // for the delay line and the interpolating tap.
        juce::AudioBuffer<float> square (2, blockSize * 20);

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
        MyFirstChorusAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::rate, 2.5f);
        setParameterValue (processor, ParamIDs::depth, 75.0f);
        setParameterValue (processor, ParamIDs::mix, 35.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstChorusAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* rate = restored.getValueTreeState().getParameter (ParamIDs::rate);
        auto* depth = restored.getValueTreeState().getParameter (ParamIDs::depth);

        check (std::abs (rate->convertFrom0to1 (rate->getValue()) - 2.5f) < 0.05f
                   && std::abs (depth->convertFrom0to1 (depth->getValue()) - 75.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
