// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <initializer_list>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstPlateReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPlateReverbAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstPlateReverbAudioProcessor& processor,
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

    double wetRms (float lowCutHz, double frequency, double decaySeconds, double seconds)
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::lowCut, lowCutHz);
        setParameterValue (processor, ParamIDs::decay, (float) decaySeconds);
        setParameterValue (processor, ParamIDs::mod, 0.0f);
        prepare (processor);

        auto buffer = makeSine (frequency, seconds);
        processAll (processor, buffer);

        return rms (buffer, (int) (sampleRate * 0.5), (int) (sampleRate * 0.4));
    }
}

//==============================================================================
int main()
{
    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::lowCut, 500.0f);
        setParameterValue (processor, ParamIDs::decay, 12.0f);
        setParameterValue (processor, ParamIDs::mod, 100.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.200);
        auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference, 1.0e-6f),
               "mix at 0 % passes the input through unchanged, whatever Output says");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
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
    {
        MyFirstPlateReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        // Let the 20 ms crossfade reach the dry side before the signal arrives.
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
        MyFirstPlateReverbAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> silence (2, blockSize * 8);
        silence.clear();

        processAll (processor, silence);

        check (isFinite (silence) && peakMagnitude (silence) < 1.0e-9f,
               "silence in stays silence out and never becomes NaN");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::decay, 3.0f);
        prepare (processor);

        auto buffer = makeImpulse ((int) (sampleRate * 2.0));
        processAll (processor, buffer);

        const auto tail = rms (buffer, (int) (sampleRate * 0.150), (int) (sampleRate * 0.100));

        check (tail > 1.0e-5, "an impulse leaves an audible tail 150 ms later");
        check (isFinite (buffer), "the plate tail stays finite");
    }

    //--------------------------------------------------------------------------
    {
        const auto longTail = [] (double decaySeconds)
        {
            MyFirstPlateReverbAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::decay, (float) decaySeconds);
            setParameterValue (processor, ParamIDs::mod, 0.0f);
            prepare (processor);

            auto buffer = makeImpulse ((int) (sampleRate * 1.5));
            processAll (processor, buffer);

            return rms (buffer, (int) (sampleRate * 0.800), (int) (sampleRate * 0.200));
        };

        const auto longRms = longTail (8.0);
        const auto shortRms = longTail (0.3);

        check (longRms > shortRms * 10.0 && longRms > 1.0e-6,
               "a long decay still rings when a short decay has died away");
    }

    //--------------------------------------------------------------------------
    {
        const auto fullLowEnd = wetRms (20.0f, 100.0, 2.0, 1.0);
        const auto cutLowEnd = wetRms (500.0f, 100.0, 2.0, 1.0);

        check (cutLowEnd < fullLowEnd * 0.25,
               "low cut removes the low end before it reaches the plate");
    }

    //--------------------------------------------------------------------------
    {
        const auto difference = [] (float width)
        {
            MyFirstPlateReverbAudioProcessor processor;
            setParameterValue (processor, ParamIDs::mix, 100.0f);
            setParameterValue (processor, ParamIDs::width, width);
            setParameterValue (processor, ParamIDs::mod, 0.0f);
            prepare (processor);

            auto buffer = makeSine (1000.0, 1.0);
            processAll (processor, buffer);

            float maximumDifference = 0.0f;

            for (int i = (int) (sampleRate * 0.2); i < buffer.getNumSamples(); ++i)
                maximumDifference = juce::jmax (maximumDifference,
                                                std::abs (buffer.getSample (0, i)
                                                          - buffer.getSample (1, i)));

            return maximumDifference;
        };

        check (difference (0.0f) < 1.0e-6f,
               "width at 0 % makes the wet signal mono");
        check (difference (100.0f) > 1.0e-3f,
               "width at 100 % gives the two tank outputs different channels");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 200.0f);
        setParameterValue (processor, ParamIDs::mod, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse ((int) (sampleRate * 1.0));
        processAll (processor, buffer);

        const auto beforePredelay = rms (buffer, 0, (int) (sampleRate * 0.180));
        const auto afterPredelay = rms (buffer, (int) (sampleRate * 0.350), (int) (sampleRate * 0.200));

        check (beforePredelay < 1.0e-9, "pre-delay keeps the plate silent until it opens");
        check (afterPredelay > 1.0e-6, "the plate speaks after the pre-delay");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, 1);

        auto buffer = juce::AudioBuffer<float> (1, (int) (sampleRate * 0.5));
        fillWithSine (buffer, 1000.0, sampleRate);

        processAll (processor, buffer);

        check (isFinite (buffer) && peakMagnitude (buffer) > 1.0e-4f,
               "a mono bus produces a finite wet signal");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        juce::AudioBuffer<float> square (2, (int) (sampleRate * 3.0));

        for (int channel = 0; channel < square.getNumChannels(); ++channel)
        {
            auto* samples = square.getWritePointer (channel);

            for (int i = 0; i < square.getNumSamples(); ++i)
                samples[i] = (i / 24) % 2 == 0 ? 1.0f : -1.0f;
        }

        setParameterValue (processor, ParamIDs::decay, 12.0f);
        setParameterValue (processor, ParamIDs::damping, 16000.0f);
        setParameterValue (processor, ParamIDs::mod, 100.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);
        processAll (processor, square);

        check (isFinite (square), "a full-scale square wave keeps every sample finite");
        check (peakMagnitude (square) < 20.0f, "the plate does not run away");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;

        struct ParameterCase
        {
            const char* id;
            std::initializer_list<float> values;
        };

        const ParameterCase cases[] = {
            { ParamIDs::predelay, { 0.0f, 20.0f, 0.1f, 199.9f, 200.0f } },
            { ParamIDs::decay,    { 0.2f, 0.6f, 2.5f, 12.0f } },
            { ParamIDs::damping,  { 500.0f, 999.0f, 8000.0f, 16000.0f } },
            { ParamIDs::lowCut,   { 20.0f, 100.0f, 500.0f } },
            { ParamIDs::mod,      { 0.0f, 30.0f, 100.0f } },
            { ParamIDs::width,    { 0.0f, 100.0f } },
            { ParamIDs::mix,      { 0.0f, 30.0f, 100.0f } },
            { ParamIDs::output,   { -12.0f, 0.0f, 12.0f } },
        };

        for (const auto& testCase : cases)
        {
            auto* parameter = processor.getValueTreeState().getParameter (testCase.id);

            for (const auto value : testCase.values)
            {
                const auto first = parameter->getText (parameter->convertTo0to1 (value), 32);
                const auto back = parameter->convertFrom0to1 (
                    parameter->getValueForText (first));
                const auto second = parameter->getText (parameter->convertTo0to1 (back), 32);
                const auto message = juce::String (testCase.id) + " text settles: "
                                     + first + " -> " + second;

                check (first == second, message.toRawUTF8());
            }
        }

        auto* predelay = processor.getValueTreeState().getParameter (ParamIDs::predelay);
        auto* decay = processor.getValueTreeState().getParameter (ParamIDs::decay);

        check (predelay->getText (predelay->convertTo0to1 (20.0f), 32).contains ("ms"),
               "pre-delay is shown in milliseconds");
        check (decay->getText (decay->convertTo0to1 (2.5f), 32).contains (" s"),
               "decay is shown in seconds");
    }

    //--------------------------------------------------------------------------
    {
        MyFirstPlateReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::predelay, 80.0f);
        setParameterValue (processor, ParamIDs::decay, 6.0f);
        setParameterValue (processor, ParamIDs::damping, 3000.0f);
        setParameterValue (processor, ParamIDs::lowCut, 120.0f);
        setParameterValue (processor, ParamIDs::mod, 60.0f);
        setParameterValue (processor, ParamIDs::width, 40.0f);
        setParameterValue (processor, ParamIDs::mix, 55.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstPlateReverbAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto valueOf = [&restored] (const char* id)
        {
            auto* parameter = restored.getValueTreeState().getParameter (id);
            return parameter->convertFrom0to1 (parameter->getValue());
        };

        check (std::abs (valueOf (ParamIDs::predelay) - 80.0f) < 0.1f
                   && std::abs (valueOf (ParamIDs::decay) - 6.0f) < 0.05f
                   && std::abs (valueOf (ParamIDs::damping) - 3000.0f) < 10.0f
                   && std::abs (valueOf (ParamIDs::lowCut) - 120.0f) < 0.5f
                   && std::abs (valueOf (ParamIDs::mod) - 60.0f) < 0.1f
                   && std::abs (valueOf (ParamIDs::width) - 40.0f) < 0.1f
                   && std::abs (valueOf (ParamIDs::mix) - 55.0f) < 0.1f
                   && std::abs (valueOf (ParamIDs::output) + 3.0f) < 0.1f,
               "session state round-trips through get/setStateInformation");
    }

    return report();
}
