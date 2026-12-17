// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstConvolutionReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    float getParameterValue (MyFirstConvolutionReverbAudioProcessor& processor,
                             const char* parameterID)
    {
        return processor.getValueTreeState().getRawParameterValue (parameterID)->load();
    }

    void prepare (MyFirstConvolutionReverbAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstConvolutionReverbAudioProcessor& processor,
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
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, 440.0, sampleRate);
        return buffer;
    }

    float maxAbs (const juce::AudioBuffer<float>& buffer, int start, int end)
    {
        float maximum = 0.0f;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = start; i < end; ++i)
                maximum = juce::jmax (maximum, std::abs (buffer.getSample (channel, i)));

        return maximum;
    }

    double energy (const juce::AudioBuffer<float>& buffer, int start, int end)
    {
        double total = 0.0;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = start; i < end; ++i)
            {
                const auto sample = buffer.getSample (channel, i);
                total += (double) sample * (double) sample;
            }

        return total;
    }
}

int main()
{
    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (0.5);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "Mix 0 % passes the input through unchanged");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 1.0f);
        setParameterValue (processor, ParamIDs::decay, 1.0f);
        setParameterValue (processor, ParamIDs::predelay, 20.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        check (processor.getImpulseSize() > 0,
               "prepareToPlay loads a generated impulse response");

        auto buffer = makeImpulse ((int) (1.5 * sampleRate));
        processAll (processor, buffer);

        const auto predelaySamples = (int) std::round (0.020 * sampleRate);

        check (maxAbs (buffer, 0, predelaySamples - 2) < 1.0e-7f,
               "Pre-delay keeps the output silent before the impulse response");
        check (maxAbs (buffer, predelaySamples, predelaySamples + 128) > 1.0e-6f,
               "The impulse response starts after the pre-delay");
        check (energy (buffer, predelaySamples, buffer.getNumSamples()) > 1.0e-6,
               "Convolution produces a tail after the impulse");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 2.0f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        setParameterValue (processor, ParamIDs::decay, 0.5f);
        prepare (processor);
        auto shortTail = makeImpulse ((int) (2.0 * sampleRate));
        processAll (processor, shortTail);

        setParameterValue (processor, ParamIDs::decay, 4.0f);
        prepare (processor);
        auto longTail = makeImpulse ((int) (2.0 * sampleRate));
        processAll (processor, longTail);

        const auto start = (int) (1.2 * sampleRate);
        const auto end = (int) (1.9 * sampleRate);

        check (energy (longTail, start, end) > energy (shortTail, start, end) * 10.0,
               "A longer decay keeps substantially more late energy");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 0.5f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::width, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeImpulse ((int) (1.0 * sampleRate));
        processAll (processor, buffer);

        bool mono = true;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)) > 1.0e-6f)
                mono = false;

        check (mono, "Width 0 % collapses the wet signal to mono");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (0.5);
        const auto dry = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "The Bypass parameter passes the input through");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        // Let the 20 ms bypass ramp reach zero before measuring.
        auto warmUp = makeSine (0.1);
        processAll (processor, warmUp, true);

        auto buffer = makeSine (0.5);
        const auto dry = buffer;

        processAll (processor, buffer, true);

        check (buffersMatch (buffer, dry, 1.0e-6f),
               "processBlockBypassed passes the input through after the ramp");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 0.5f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::width, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (0.5 * sampleRate));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        processAll (processor, buffer);

        check (std::isfinite (buffer.getSample (0, 0))
                   && energy (buffer, 0, buffer.getNumSamples()) > 1.0e-6,
               "Mono input still produces a finite wet signal");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::size, 1.5f);
        setParameterValue (processor, ParamIDs::decay, 3.0f);
        setParameterValue (processor, ParamIDs::damping, 4000.0f);
        setParameterValue (processor, ParamIDs::predelay, 55.0f);
        setParameterValue (processor, ParamIDs::width, 40.0f);
        setParameterValue (processor, ParamIDs::mix, 70.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstConvolutionReverbAudioProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (approxEqual (getParameterValue (restored, ParamIDs::size), 1.5f, 1.0e-3f)
                   && approxEqual (getParameterValue (restored, ParamIDs::decay), 3.0f, 1.0e-3f)
                   && approxEqual (getParameterValue (restored, ParamIDs::damping), 4000.0f, 1.0e-2f)
                   && approxEqual (getParameterValue (restored, ParamIDs::predelay), 55.0f, 1.0e-3f)
                   && approxEqual (getParameterValue (restored, ParamIDs::width), 40.0f, 1.0e-3f)
                   && approxEqual (getParameterValue (restored, ParamIDs::mix), 70.0f, 1.0e-3f),
               "State save and restore round-trips every parameter");
    }

    {
        MyFirstConvolutionReverbAudioProcessor processor;

        check (processor.hasEditor(), "The processor exposes an editor");
        check (processor.getTailLengthSeconds() > 0.0,
               "The reported tail length covers the generated impulse response");
    }

    return report();
}
