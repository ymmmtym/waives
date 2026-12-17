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

    void setParameterValue (MyFirstDeReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstDeReverbAudioProcessor& processor, int channels = 2,
                  double rate = sampleRate)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstDeReverbAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, float amplitude, double seconds,
                                       int channels = 2)
    {
        juce::AudioBuffer<float> buffer (channels, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        for (int channel = 0; channel < channels; ++channel)
            buffer.applyGain (channel, 0, buffer.getNumSamples(), amplitude);

        return buffer;
    }

    // A loud direct hit followed by a decaying ambience tail: the case a
    // de-reverb is meant to shorten.
    juce::AudioBuffer<float> makeDirectAndTail (int channels = 2)
    {
        const auto total = (int) (sampleRate * 1.2);
        const auto hitSamples = (int) (sampleRate * 0.1);

        juce::AudioBuffer<float> buffer (channels, total);

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < total; ++i)
            {
                const auto tone = std::sin (2.0 * juce::MathConstants<double>::pi
                                            * 1000.0 * (double) i / sampleRate);

                if (i < hitSamples)
                {
                    samples[i] = (float) (0.8 * tone);
                }
                else
                {
                    const auto intoTail = (double) (i - hitSamples) / sampleRate;
                    const auto decay = std::exp (-intoTail / 0.12);
                    samples[i] = (float) (0.25 * decay * tone);
                }
            }
        }

        return buffer;
    }

    // The wet path fades out over 20 ms when the plugin is bypassed, so the
    // bypass checks settle that ramp on silence before comparing.
    void settle (MyFirstDeReverbAudioProcessor& processor, bool hostBypass)
    {
        juce::AudioBuffer<float> silence (2, blockSize * 4);
        silence.clear();
        processAll (processor, silence, hostBypass);
    }

    float rmsOver (const juce::AudioBuffer<float>& buffer, int startSample, int endSample)
    {
        double sum = 0.0;
        int count = 0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            for (int i = startSample; i < endSample; ++i)
            {
                const auto value = (double) buffer.getSample (channel, i);
                sum += value * value;
                ++count;
            }
        }

        if (count == 0)
            return 0.0f;

        return (float) std::sqrt (sum / (double) count);
    }
}

int main()
{
    //------------------------------------------------------------------ bypass
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        setParameterValue (processor, ParamIDs::depth, 24.0f);

        auto input = makeDirectAndTail();
        auto output = makeDirectAndTail();

        settle (processor, true);
        processAll (processor, output, true);   // host bypass path
        check (buffersMatch (input, output, 1.0e-6f),
               "host bypass passes the input through bit-exactly");

        MyFirstDeReverbAudioProcessor parameterBypass;
        prepare (parameterBypass);
        setParameterValue (parameterBypass, ParamIDs::bypass, 1.0f);
        setParameterValue (parameterBypass, ParamIDs::depth, 24.0f);

        auto parameterOutput = makeDirectAndTail();
        settle (parameterBypass, false);
        processAll (parameterBypass, parameterOutput);
        check (buffersMatch (input, parameterOutput, 1.0e-6f),
               "bypass parameter passes the input through bit-exactly");
    }

    //------------------------------------------------------ zero depth is dry
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::depth, 0.0f);

        auto input = makeDirectAndTail();
        auto output = makeDirectAndTail();

        processAll (processor, output);
        check (buffersMatch (input, output, 1.0e-6f),
               "a depth of 0 dB leaves the signal untouched");
    }

    //------------------------------------------------- steady tone is not gated
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sensitivity, -6.0f);
        setParameterValue (processor, ParamIDs::depth, 24.0f);
        setParameterValue (processor, ParamIDs::speed, 30.0f);

        auto buffer = makeSine (1000.0, 0.25f, 1.0);
        const auto before = rmsOver (buffer, (int) (sampleRate * 0.5), (int) (sampleRate * 1.0));

        processAll (processor, buffer);
        const auto after = rmsOver (buffer, (int) (sampleRate * 0.5), (int) (sampleRate * 1.0));

        const auto changeDb = 20.0f * std::log10 (after / before);
        check (std::abs (changeDb) < 0.5f,
               "a continuous tone keeps its level (no false gating)");
    }

    //-------------------------------------------------- tail is shortened
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::sensitivity, -6.0f);
        setParameterValue (processor, ParamIDs::depth, 30.0f);
        setParameterValue (processor, ParamIDs::speed, 40.0f);

        auto reference = makeDirectAndTail();
        auto processed = makeDirectAndTail();

        const auto tailStart = (int) (sampleRate * 0.4);
        const auto tailEnd   = (int) (sampleRate * 1.2);
        const auto referenceRms = rmsOver (reference, tailStart, tailEnd);

        processAll (processor, processed);
        const auto processedRms = rmsOver (processed, tailStart, tailEnd);

        const auto reductionDb = 20.0f * std::log10 (referenceRms / processedRms);
        check (reductionDb > 10.0f,
               "the ambience tail is attenuated by more than 10 dB");

        // The direct hit has to survive: the de-reverb must not act as a gate
        // on the transient itself.
        const auto hitReference = rmsOver (reference, 0, (int) (sampleRate * 0.09));
        const auto hitProcessed = rmsOver (processed, 0, (int) (sampleRate * 0.09));
        const auto hitChangeDb = 20.0f * std::log10 (hitProcessed / hitReference);
        check (hitChangeDb > -1.0f,
               "the direct hit keeps its level while the tail is removed");
    }

    //------------------------------------------------ depth caps the amount
    {
        MyFirstDeReverbAudioProcessor shallow;
        prepare (shallow);
        setParameterValue (shallow, ParamIDs::sensitivity, -6.0f);
        setParameterValue (shallow, ParamIDs::depth, 6.0f);
        setParameterValue (shallow, ParamIDs::speed, 40.0f);

        auto processed = makeDirectAndTail();
        processAll (shallow, processed);

        const auto tailStart = (int) (sampleRate * 0.4);
        const auto tailEnd   = (int) (sampleRate * 1.2);
        const auto reference = makeDirectAndTail();
        const auto reductionDb = 20.0f * std::log10 (rmsOver (reference, tailStart, tailEnd)
                                                     / rmsOver (processed, tailStart, tailEnd));

        check (reductionDb > 2.0f && reductionDb < 8.0f,
               "the depth control caps the attenuation (6 dB stays near 6 dB)");
    }

    //----------------------------------------------------------- mono input
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor, 1);

        auto buffer = makeDirectAndTail (1);
        processAll (processor, buffer);

        bool finite = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            finite = finite && std::isfinite (buffer.getSample (0, i));

        check (finite, "a mono input produces finite samples");
        check (processor.getCurrentReductionDb() > 0.0f,
               "the tail reduction is reported for the editor");
    }

    //-------------------------------------------- block size changes are safe
    {
        MyFirstDeReverbAudioProcessor processor;
        prepare (processor);

        auto first = makeSine (440.0, 0.3f, 0.2);
        processAll (processor, first);

        // A host may re-prepare with a different block size at any time.
        processor.setPlayConfigDetails (2, 2, 96000.0, 128);
        processor.prepareToPlay (96000.0, 128);

        juce::AudioBuffer<float> second (2, 300);
        fillWithSine (second, 440.0, 96000.0);
        processAll (processor, second);

        bool finite = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < second.getNumSamples(); ++i)
                finite = finite && std::isfinite (second.getSample (channel, i));

        check (finite, "re-preparing at a new sample rate and block size is safe");
    }

    //------------------------------------------------------------ state save
    {
        MyFirstDeReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::depth, 21.5f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstDeReverbAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        auto* parameter = restored.getValueTreeState().getParameter (ParamIDs::depth);
        check (std::abs (parameter->convertFrom0to1 (parameter->getValue()) - 21.5f) < 0.2f,
               "the depth parameter survives a state save and restore");
    }

    return report();
}
