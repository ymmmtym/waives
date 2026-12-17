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

    // The default Time is 375 ms, which is exactly 18000 samples at 48 kHz.
    constexpr int expectedDelaySamples = 18000;

    void setParameterValue (MyFirstTapeEchoAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTapeEchoAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstTapeEchoAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (int lengthSamples)
    {
        juce::AudioBuffer<float> buffer (2, lengthSamples);
        buffer.clear();

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.setSample (channel, 0, 1.0f);

        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    float windowPeak (const juce::AudioBuffer<float>& buffer, int channel,
                      int start, int length)
    {
        float peak = 0.0f;

        for (int i = 0; i < length; ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, start + i)));

        return peak;
    }

    double windowRms (const juce::AudioBuffer<float>& buffer, int channel,
                      int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return std::sqrt (sum / (double) length);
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
        // With no feedback and no wow, the impulse must come back at exactly the
        // delay time, at the input level.
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::time, 375.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (expectedDelaySamples * 3);
        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, expectedDelaySamples)) > 0.99f,
               "the first echo lands at the delay time at input level");
        check (windowPeak (buffer, 0, 1, expectedDelaySamples - 200) < 1.0e-5f,
               "nothing leaks before the first echo");
        check (windowPeak (buffer, 1, expectedDelaySamples - 50, 100) > 0.99f,
               "the right channel echoes as well");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // Let the crossfade reach the dry side before the impulse arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeImpulse (expectedDelaySamples * 2);
        processAll (processor, buffer, true);

        check (windowPeak (buffer, 0, expectedDelaySamples - 50, 100) < 1.0e-5f,
               "host bypass never lets the echo through");
    }

    //--------------------------------------------------------------------------
    {
        // Feedback 60 % must produce a second repeat, quieter than the first.
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 60.0f);
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::drive, 0.0f);
        setParameterValue (processor, ParamIDs::tone, 16000.0f);
        prepare (processor);

        auto buffer = makeImpulse (expectedDelaySamples * 3);
        processAll (processor, buffer);

        const auto first = std::abs (buffer.getSample (0, expectedDelaySamples));
        const auto second = std::abs (buffer.getSample (0, expectedDelaySamples * 2));

        check (second > 0.10f, "feedback produces a second repeat");
        check (second < first, "each repeat is quieter than the one before");
    }

    //--------------------------------------------------------------------------
    {
        // A low Tone setting must take the high frequencies out of the repeats.
        const auto repeatRms = [] (float toneHz)
        {
            MyFirstTapeEchoAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, 70.0f);
            setParameterValue (processor, ParamIDs::wow, 0.0f);
            setParameterValue (processor, ParamIDs::drive, 0.0f);
            setParameterValue (processor, ParamIDs::tone, toneHz);
            prepare (processor);

            auto buffer = makeSine (4000.0, 2.000);
            processAll (processor, buffer);

            return windowRms (buffer, 0, expectedDelaySamples * 3, 4800);
        };

        const auto bright = repeatRms (16000.0f);
        const auto dark = repeatRms (800.0f);

        check (bright > 1.0e-4, "the bright setting keeps the repeats alive");
        check (dark < bright * 0.5, "a low Tone setting darkens the repeats");
    }

    //--------------------------------------------------------------------------
    {
        // Drive saturates the feedback path, so the repeats are compressed.
        const auto secondRepeat = [] (float driveDb)
        {
            MyFirstTapeEchoAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::feedback, 80.0f);
            setParameterValue (processor, ParamIDs::wow, 0.0f);
            setParameterValue (processor, ParamIDs::drive, driveDb);
            setParameterValue (processor, ParamIDs::tone, 16000.0f);
            prepare (processor);

            auto buffer = makeImpulse (expectedDelaySamples * 3);
            processAll (processor, buffer);

            return std::abs (buffer.getSample (0, expectedDelaySamples * 2));
        };

        const auto clean = secondRepeat (0.0f);
        const auto driven = secondRepeat (18.0f);

        check (driven < clean * 0.5, "Drive compresses the repeats");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::wow, 0.0f);
        setParameterValue (processor, ParamIDs::output, -6.0f);
        prepare (processor);

        auto buffer = makeImpulse (expectedDelaySamples * 2);
        processAll (processor, buffer);

        const auto echo = std::abs (buffer.getSample (0, expectedDelaySamples));

        check (std::abs (echo - 0.501f) < 0.01f,
               "output gain trims the echo by 6 dB");
    }

    //--------------------------------------------------------------------------
    {
        // Wow modulates the read position, so the echo is smeared in time.
        MyFirstTapeEchoAudioProcessor still;
        setParameterValue (still, ParamIDs::mix, 100.0f);
        setParameterValue (still, ParamIDs::feedback, 0.0f);
        setParameterValue (still, ParamIDs::wow, 0.0f);
        prepare (still);

        MyFirstTapeEchoAudioProcessor wobbling;
        setParameterValue (wobbling, ParamIDs::mix, 100.0f);
        setParameterValue (wobbling, ParamIDs::feedback, 0.0f);
        setParameterValue (wobbling, ParamIDs::wow, 100.0f);
        prepare (wobbling);

        auto steady = makeImpulse (expectedDelaySamples + 2000);
        auto wobbled = steady;

        processAll (still, steady);
        processAll (wobbling, wobbled);

        check (! buffersMatch (steady, wobbled, 1.0e-4f),
               "wow and flutter move the echo away from the steady position");
        check (isFinite (wobbled), "a fully modulated echo stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // The right channel's modulation is a quarter cycle behind, so identical
        // input on both channels must not come out identical.
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::wow, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 40.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 1.500);
        processAll (processor, buffer);

        float maximumDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximumDifference = juce::jmax (maximumDifference,
                                            std::abs (buffer.getSample (0, i)
                                                      - buffer.getSample (1, i)));

        check (maximumDifference > 1.0e-3f,
               "the two channels differ, so a mono source comes back wide");
    }

    //--------------------------------------------------------------------------
    {
        // Maximum feedback with drive must not run away or produce NaN.
        MyFirstTapeEchoAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 95.0f);
        setParameterValue (processor, ParamIDs::drive, 18.0f);
        prepare (processor);

        auto buffer = makeSine (200.0, 4.000, 0.9f);
        processAll (processor, buffer);

        check (isFinite (buffer), "maximum feedback keeps every sample finite");
        check (buffer.getMagnitude (0, 0, buffer.getNumSamples()) < 8.0f,
               "maximum feedback does not run away");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        processor.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::feedback, 0.0f);
        setParameterValue (processor, ParamIDs::wow, 0.0f);

        juce::AudioBuffer<float> buffer (1, expectedDelaySamples * 2);
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        processAll (processor, buffer);

        check (std::abs (buffer.getSample (0, expectedDelaySamples)) > 0.99f,
               "a mono layout echoes on its single channel");
        check (isFinite (buffer), "the mono echo stays finite");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so the millisecond format must parse back to the same value.
    {
        MyFirstTapeEchoAudioProcessor processor;
        auto* time = processor.getValueTreeState().getParameter (ParamIDs::time);

        for (const auto value : { 10.0f, 375.0f, 999.9f, 1000.0f, 2000.0f })
        {
            const auto first = time->getText (time->convertTo0to1 (value), 32);
            const auto back = time->convertFrom0to1 (time->getValueForText (first));
            const auto second = time->getText (time->convertTo0to1 (back), 32);
            const auto message = "time text settles: " + first + " -> " + second;

            check (first == second, message.toRawUTF8());
            check (std::abs (back - value) < 0.1f,
                   (juce::String ("time text parses back: ") + first).toRawUTF8());
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstTapeEchoAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::time, 600.0f);
        setParameterValue (processor, ParamIDs::feedback, 70.0f);
        setParameterValue (processor, ParamIDs::wow, 60.0f);
        setParameterValue (processor, ParamIDs::tone, 2500.0f);
        setParameterValue (processor, ParamIDs::drive, 9.0f);
        setParameterValue (processor, ParamIDs::mix, 45.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstTapeEchoAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* time = restored.getValueTreeState().getParameter (ParamIDs::time);
        auto* feedback = restored.getValueTreeState().getParameter (ParamIDs::feedback);

        check (std::abs (time->convertFrom0to1 (time->getValue()) - 600.0f) < 0.5f
                   && std::abs (feedback->convertFrom0to1 (feedback->getValue()) - 70.0f) < 0.05f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
