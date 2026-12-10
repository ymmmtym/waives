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

    void setParameterValue (MyFirstVocoderAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVocoderAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstVocoderAudioProcessor& processor,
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
                                       int channels = 2, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer)
    {
        float peak = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            peak = juce::jmax (peak, buffer.getMagnitude (channel, 0, buffer.getNumSamples()));

        return peak;
    }

    double rms (const juce::AudioBuffer<float>& buffer)
    {
        double sum = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            const auto* samples = buffer.getReadPointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                sum += (double) samples[i] * (double) samples[i];
        }

        return std::sqrt (sum / (double) (buffer.getNumSamples() * buffer.getNumChannels()));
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
        MyFirstVocoderAudioProcessor processor;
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
        MyFirstVocoderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "the bypass parameter passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling);

        auto buffer = makeSine (440.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "engaging bypass mid-session fades to an exact pass-through");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // The wet mix is still at its default: let the fade to dry complete.
        juce::AudioBuffer<float> settling (2, (int) (sampleRate * 0.100));
        settling.clear();
        processAll (processor, settling, true);

        auto buffer = makeSine (440.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "host bypass passes the input through unchanged");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out: the internal carrier never leaks");
    }

    //--------------------------------------------------------------------------
    {
        // A saw carrier is the normal setting; a 440 Hz sine must excite the
        // bands around 440 Hz and come out as a finite, audible signal.
        MyFirstVocoderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::carrier, 0.0f);
        setParameterValue (processor, ParamIDs::pitch, 110.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.300);
        processAll (processor, buffer);

        check (isFinite (buffer), "the saw-carrier vocoder stays finite");
        check (rms (buffer) > 1.0e-4, "the saw-carrier vocoder produces an audible signal");
        check (peakMagnitude (buffer) < 8.0f, "the saw-carrier vocoder does not run away");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::carrier, 1.0f);   // square
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (220.0, 0.300);
        processAll (processor, buffer);

        check (isFinite (buffer), "the square-carrier vocoder stays finite");
        check (rms (buffer) > 1.0e-4, "the square-carrier vocoder produces an audible signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::carrier, 2.0f);   // noise
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (880.0, 0.300);
        processAll (processor, buffer);

        check (isFinite (buffer), "the noise-carrier vocoder stays finite");
        check (rms (buffer) > 1.0e-4, "the noise-carrier vocoder produces an audible signal");
    }

    //--------------------------------------------------------------------------
    // Output trims the effect, so a fully wet signal follows it while the dry
    // side stays at unity.
    {
        const auto wetRms = [] (float outputDb)
        {
            MyFirstVocoderAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::output, outputDb);
            prepare (processor);

            auto buffer = makeSine (440.0, 0.300);
            processAll (processor, buffer);

            return rms (buffer);
        };

        const auto unity = wetRms (0.0f);
        const auto trimmed = wetRms (-6.0f);
        const auto differenceDb = juce::Decibels::gainToDecibels ((float) (trimmed / unity));

        check (std::abs (differenceDb + 6.0f) < 0.1f,
               "output gain trims a fully wet signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeSine (330.0, 0.200, 1);
        processAll (processor, buffer);

        check (isFinite (buffer) && rms (buffer) > 1.0e-4,
               "mono layouts process through the same band bank");
    }

    //--------------------------------------------------------------------------
    {
        // A hot, harmonically dense input is the worst case for the envelope
        // ratio and the summed band bank.
        MyFirstVocoderAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 10.0f);
        prepare (processor);

        juce::AudioBuffer<float> square (2, blockSize * 20);

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 12) % 2 == 0 ? 2.0f : -2.0f;
        }

        processAll (processor, square);

        check (isFinite (square), "an extreme square wave keeps every sample finite");
        check (peakMagnitude (square) < 20.0f, "an extreme square wave does not run away");
    }

    //--------------------------------------------------------------------------
    // The CLAP validator feeds every parameter through value -> text -> value ->
    // text, so the formatters have to settle.
    {
        MyFirstVocoderAudioProcessor processor;
        auto& state = processor.getValueTreeState();

        const struct
        {
            const char* id;
            std::initializer_list<float> values;
        } cases[] = {
            { ParamIDs::pitch,   { 40.0f, 110.0f, 400.0f } },
            { ParamIDs::attack,  { 1.0f, 5.0f, 100.0f } },
            { ParamIDs::release, { 10.0f, 60.0f, 500.0f } },
            { ParamIDs::output,  { -24.0f, 0.0f, 12.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = state.getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);
                const auto message = juce::String (testCase.id) + " text settles: "
                                     + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }
    }

    //--------------------------------------------------------------------------
    {
        MyFirstVocoderAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::carrier, 2.0f);
        setParameterValue (processor, ParamIDs::pitch, 220.0f);
        setParameterValue (processor, ParamIDs::attack, 20.0f);
        setParameterValue (processor, ParamIDs::release, 200.0f);
        setParameterValue (processor, ParamIDs::mix, 40.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstVocoderAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto& restoredState = restored.getValueTreeState();
        auto* carrier = restoredState.getParameter (ParamIDs::carrier);
        auto* pitch   = restoredState.getParameter (ParamIDs::pitch);
        auto* attack  = restoredState.getParameter (ParamIDs::attack);
        auto* release = restoredState.getParameter (ParamIDs::release);
        auto* mix     = restoredState.getParameter (ParamIDs::mix);

        check (std::abs (carrier->convertFrom0to1 (carrier->getValue()) - 2.0f) < 0.01f
                   && std::abs (pitch->convertFrom0to1 (pitch->getValue()) - 220.0f) < 0.5f
                   && std::abs (attack->convertFrom0to1 (attack->getValue()) - 20.0f) < 0.1f
                   && std::abs (release->convertFrom0to1 (release->getValue()) - 200.0f) < 0.5f
                   && std::abs (mix->convertFrom0to1 (mix->getValue()) - 40.0f) < 0.1f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
