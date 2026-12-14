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

    void setParameterValue (MyFirstCenterExtractorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstCenterExtractorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstCenterExtractorAudioProcessor& processor,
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

    // Both channels carry the same signal: pure centre content.
    juce::AudioBuffer<float> makeCenterTone (double frequency, double seconds,
                                             float amplitude = 0.4f)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            const auto value = amplitude * (float) std::sin (increment * i);
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, value);
        }

        return buffer;
    }

    // The two channels are exact opposites: pure side content.
    juce::AudioBuffer<float> makeSideTone (double frequency, double seconds,
                                           float amplitude = 0.4f)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            const auto value = amplitude * (float) std::sin (increment * i);
            buffer.setSample (0, i, value);
            buffer.setSample (1, i, -value);
        }

        return buffer;
    }

    // Centre plus a different side tone, so removal and preservation are both
    // visible in one buffer.
    juce::AudioBuffer<float> makeCenterPlusSide (double seconds)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto centreIncrement = 2.0 * juce::MathConstants<double>::pi * 1000.0 / sampleRate;
        const auto sideIncrement   = 2.0 * juce::MathConstants<double>::pi * 3000.0 / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            const auto centre = 0.25f * (float) std::sin (centreIncrement * i);
            const auto side   = 0.25f * (float) std::sin (sideIncrement * i);

            buffer.setSample (0, i, centre + side);
            buffer.setSample (1, i, centre - side);
        }

        return buffer;
    }

    juce::AudioBuffer<float> makeWideStereo (double seconds)
    {
        const auto length = (int) (sampleRate * seconds);
        juce::AudioBuffer<float> buffer (2, length);
        const auto increment = 2.0 * juce::MathConstants<double>::pi * 440.0 / sampleRate;

        for (int i = 0; i < length; ++i)
        {
            buffer.setSample (0, i, 0.4f * (float) std::sin (increment * i));
            buffer.setSample (1, i, 0.3f * (float) std::sin (increment * i + 0.9));
        }

        return buffer;
    }

    double rms (const juce::AudioBuffer<float>& buffer, int startSample = 0)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = startSample; i < buffer.getNumSamples(); ++i)
            {
                const auto value = (double) buffer.getSample (channel, i);
                sum += value * value;
                ++count;
            }

        return count > 0 ? std::sqrt (sum / (double) count) : 0.0;
    }

    float maximumChannelDifference (const juce::AudioBuffer<float>& buffer)
    {
        float maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = juce::jmax (maximum,
                                  std::abs (buffer.getSample (0, i)
                                            - buffer.getSample (1, i)));

        return maximum;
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
        // A centred 1 kHz tone sits above the 120 Hz bass preserve frequency,
        // so the default settings should remove almost all of it.
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeCenterTone (1000.0, 0.500);
        const auto skip = (int) (sampleRate * 0.100);
        const auto inputRms = rms (buffer, skip);

        processAll (processor, buffer);
        const auto outputRms = rms (buffer, skip);

        check (outputRms < inputRms * 0.1,
               "a 1 kHz centre tone is removed at the default amount");
        check (isFinite (buffer), "centre removal stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // The same tone below the bass preserve frequency must survive.
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeCenterTone (50.0, 0.500);
        const auto skip = (int) (sampleRate * 0.100);
        const auto inputRms = rms (buffer, skip);

        processAll (processor, buffer);
        const auto outputRms = rms (buffer, skip);

        check (outputRms > inputRms * 0.9,
               "a 50 Hz centre tone is kept by the bass preserve filter");
    }

    //--------------------------------------------------------------------------
    {
        // Pure side content has no centre to remove, so it passes unchanged.
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeSideTone (1000.0, 0.300);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "a pure side signal passes through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // Centre removal should leave the side component of a mixed signal.
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        auto buffer = makeCenterPlusSide (0.400);
        processAll (processor, buffer);

        check (rms (buffer, (int) (sampleRate * 0.100)) > 0.1,
               "the side component survives centre removal");
        check (maximumChannelDifference (buffer) > 0.1f,
               "the extracted output is still stereo");
        check (isFinite (buffer), "mixed centre and side stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // Amount 0 is a plain pass-through, whatever the bass frequency says.
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.300);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "amount 0 passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.300);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-7f),
               "mix 0 is an exact dry pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.300);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-7f),
               "the bypass parameter passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        // Let the wet mix fade to dry before the measured block.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeWideStereo (0.300);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        // Width 0 folds the extracted result to mono.
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::width, 0.0f);
        prepare (processor);

        auto buffer = makeWideStereo (0.300);
        processAll (processor, buffer);

        check (maximumChannelDifference (buffer) < 1.0e-6f,
               "width 0 folds the output to mono");
        check (isFinite (buffer), "width 0 stays finite");
    }

    //--------------------------------------------------------------------------
    {
        // A side signal is untouched by centre removal, so output gain alone
        // scales it by exactly the requested amount.
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSideTone (1000.0, 0.300);
        auto reference = buffer;
        reference.applyGain (juce::Decibels::decibelsToGain (6.0f));

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-5f),
               "the output gain trims the extracted signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence)
                   && silence.getMagnitude (0, silence.getNumSamples()) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        // Mono has no side component, so centre removal is skipped and only
        // the output trim applies.
        MyFirstCenterExtractorAudioProcessor processor;
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, blockSize * 4);
        fillWithSine (buffer, 1000.0, sampleRate);
        buffer.applyGain (0.4f);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mono input passes through centre removal unchanged");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator round-trips every parameter through value -> text ->
    // value -> text, so the custom labels have to parse back.
    {
        MyFirstCenterExtractorAudioProcessor processor;

        auto* amount = processor.getValueTreeState().getParameter (ParamIDs::amount);
        auto* bass   = processor.getValueTreeState().getParameter (ParamIDs::bass);
        auto* output = processor.getValueTreeState().getParameter (ParamIDs::output);

        for (const auto value : { 0.0f, 50.0f, 100.0f })
        {
            const auto first = amount->getText (amount->convertTo0to1 (value), 32);
            const auto back = amount->convertFrom0to1 (amount->getValueForText (first));
            const auto second = amount->getText (amount->convertTo0to1 (back), 32);

            check (first == second, "amount percent text settles through a value round-trip");
        }

        for (const auto value : { 20.0f, 120.0f, 1000.0f })
        {
            const auto first = bass->getText (bass->convertTo0to1 (value), 32);
            const auto back = bass->convertFrom0to1 (bass->getValueForText (first));
            const auto second = bass->getText (bass->convertTo0to1 (back), 32);

            check (first == second, "bass Hz text settles through a value round-trip");
        }

        for (const auto value : { -24.0f, 0.0f, 24.0f })
        {
            const auto first = output->getText (output->convertTo0to1 (value), 32);
            const auto back = output->convertFrom0to1 (output->getValueForText (first));
            const auto second = output->getText (output->convertTo0to1 (back), 32);

            check (first == second, "output dB text settles through a value round-trip");
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstCenterExtractorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 40.0f);
        setParameterValue (processor, ParamIDs::bass, 300.0f);
        setParameterValue (processor, ParamIDs::width, 150.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);
        setParameterValue (processor, ParamIDs::mix, 80.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstCenterExtractorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* amount = restored.getValueTreeState().getParameter (ParamIDs::amount);
        auto* bass   = restored.getValueTreeState().getParameter (ParamIDs::bass);
        auto* width  = restored.getValueTreeState().getParameter (ParamIDs::width);
        auto* output = restored.getValueTreeState().getParameter (ParamIDs::output);
        auto* mix    = restored.getValueTreeState().getParameter (ParamIDs::mix);

        check (std::abs (amount->convertFrom0to1 (amount->getValue()) - 40.0f) < 0.1f
                   && std::abs (bass->convertFrom0to1 (bass->getValue()) - 300.0f) < 0.5f
                   && std::abs (width->convertFrom0to1 (width->getValue()) - 150.0f) < 0.1f
                   && std::abs (output->convertFrom0to1 (output->getValue()) + 3.0f) < 0.05f
                   && std::abs (mix->convertFrom0to1 (mix->getValue()) - 80.0f) < 0.1f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
