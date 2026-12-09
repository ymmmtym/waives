// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <algorithm>
#include <cmath>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstVibratoAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstVibratoAudioProcessor& processor)
    {
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstVibratoAudioProcessor& processor,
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

    // Two sines with unrelated rates: no sample repeats, so a wrong delay or a
    // wrong channel mapping shows up immediately.
    juce::AudioBuffer<float> makeTestSignal (int numSamples)
    {
        juce::AudioBuffer<float> buffer (2, numSamples);

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
                samples[i] = 0.4f * std::sin (0.017f * (float) i + 0.3f * (float) channel)
                             + 0.2f * std::sin (0.11f * (float) i);
        }

        return buffer;
    }

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);

        buffer.applyGain (amplitude);

        return buffer;
    }

    /** Largest relative pitch error over the window, measured from positive-going
        zero crossings. */
    double maxPitchDeviation (const juce::AudioBuffer<float>& buffer,
                              int channel,
                              int start,
                              int length,
                              double referenceFrequency)
    {
        const auto* samples = buffer.getReadPointer (channel);

        double maxDeviation = 0.0;
        bool havePrevious = false;
        double previousIndex = 0.0;

        for (int i = start + 1; i < start + length; ++i)
        {
            const auto previous = samples[i - 1];
            const auto current = samples[i];

            if (previous < 0.0f && current >= 0.0f)
            {
                const auto fraction = (double) -previous / (double) (current - previous);
                const auto index = (double) (i - 1) + fraction;

                if (havePrevious)
                {
                    const auto frequency = sampleRate / (index - previousIndex);
                    maxDeviation = std::max (maxDeviation,
                                             std::abs (frequency - referenceFrequency)
                                                 / referenceFrequency);
                }

                havePrevious = true;
                previousIndex = index;
            }
        }

        return maxDeviation;
    }

    float maxChannelDifference (const juce::AudioBuffer<float>& buffer)
    {
        float maximum = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maximum = std::max (maximum, std::abs (buffer.getSample (0, i)
                                                   - buffer.getSample (1, i)));

        return maximum;
    }

    juce::AudioBuffer<float> oneSampleDelayed (const juce::AudioBuffer<float>& input)
    {
        juce::AudioBuffer<float> expected (input.getNumChannels(), input.getNumSamples());
        expected.clear();

        for (int channel = 0; channel < input.getNumChannels(); ++channel)
            for (int i = 1; i < input.getNumSamples(); ++i)
                expected.setSample (channel, i, input.getSample (channel, i - 1));

        return expected;
    }
}

//==============================================================================
int main()
{
    // Depth 0 % leaves the tap at exactly one sample, which is bit-transparent
    // apart from the shift itself.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 0.0f);
        setParameterValue (*processor, ParamIDs::mix, 100.0f);
        prepare (*processor);

        auto output = makeTestSignal (4096);
        const auto input = output;
        processAll (*processor, output);

        check (buffersMatch (output, oneSampleDelayed (input), 0.0f),
               "depth 0 % is a bit-exact one-sample delay");
    }

    // Mix 0 % must return the dry input untouched, whatever the LFO is doing.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 20.0f);
        setParameterValue (*processor, ParamIDs::rate, 8.0f);
        setParameterValue (*processor, ParamIDs::mix, 0.0f);
        prepare (*processor);

        auto output = makeTestSignal (4096);
        const auto input = output;
        processAll (*processor, output);

        check (buffersMatch (output, input, 0.0f), "mix 0 % passes the input through bit-exactly");
    }

    // Both bypass paths must be sample aligned: there is no latency to correct.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 15.0f);
        setParameterValue (*processor, ParamIDs::mix, 100.0f);
        prepare (*processor);

        auto warmup = makeTestSignal (2048);
        processAll (*processor, warmup);

        auto output = makeTestSignal (4096);
        const auto input = output;
        processAll (*processor, output, true);

        // The crossfade to dry takes 20 ms (960 samples at 48 kHz); after that
        // the output is the untouched dry signal.
        constexpr int fadeSamples = 2048;
        bool matches = true;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
            for (int i = fadeSamples; i < output.getNumSamples(); ++i)
                matches = matches && std::abs (output.getSample (channel, i)
                                               - input.getSample (channel, i)) <= 0.0f;

        check (matches, "processBlockBypassed() crossfades to the bit-exact dry signal");
    }

    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 15.0f);
        setParameterValue (*processor, ParamIDs::mix, 100.0f);
        setParameterValue (*processor, ParamIDs::bypass, 1.0f);
        prepare (*processor);

        auto output = makeTestSignal (4096);
        const auto input = output;
        processAll (*processor, output);

        check (buffersMatch (output, input, 0.0f), "bypass parameter is bit-transparent from the first block");
    }

    // A 1 kHz sine must bend in pitch once the depth is raised.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 20.0f);
        setParameterValue (*processor, ParamIDs::rate, 4.0f);
        setParameterValue (*processor, ParamIDs::mix, 100.0f);
        prepare (*processor);

        auto output = makeSine (1000.0, 1.5);
        processAll (*processor, output);

        const auto deviation = maxPitchDeviation (output, 0, 12000, 48000, 1000.0);

        check (deviation > 0.05, "depth 20 ms at 4 Hz bends the pitch by more than 5 %");
        check (deviation < 0.60, "the pitch bend stays within a musical range");
    }

    // Stereo offset: 0 deg keeps the channels identical, 180 deg pulls them apart.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 20.0f);
        setParameterValue (*processor, ParamIDs::rate, 5.0f);
        setParameterValue (*processor, ParamIDs::stereo, 0.0f);
        prepare (*processor);

        auto output = makeSine (1000.0, 0.5);
        processAll (*processor, output);

        check (maxChannelDifference (output) <= 0.0f,
               "stereo 0 deg keeps both channels identical for a mono input");
    }

    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 20.0f);
        setParameterValue (*processor, ParamIDs::rate, 5.0f);
        setParameterValue (*processor, ParamIDs::stereo, 180.0f);
        prepare (*processor);

        auto output = makeSine (1000.0, 0.5);
        processAll (*processor, output);

        check (maxChannelDifference (output) > 0.01f,
               "stereo 180 deg moves the two channels apart");
    }

    // Changing the rate must not break the signal, and the depth smoothing must
    // stay bounded when the knob jumps.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::depth, 0.0f);
        prepare (*processor);

        auto output = makeSine (440.0, 0.5);
        processAll (*processor, output);

        setParameterValue (*processor, ParamIDs::depth, 20.0f);
        setParameterValue (*processor, ParamIDs::rate, 12.0f);
        processAll (*processor, output);

        bool finite = true;

        for (int channel = 0; channel < output.getNumChannels(); ++channel)
            for (int i = 0; i < output.getNumSamples(); ++i)
                finite = finite && std::isfinite (output.getSample (channel, i));

        check (finite, "a full depth jump produces finite samples");
    }

    // Session round trip: every parameter is stored and restored.
    {
        auto processor = std::make_unique<MyFirstVibratoAudioProcessor>();
        setParameterValue (*processor, ParamIDs::rate, 7.5f);
        setParameterValue (*processor, ParamIDs::depth, 12.5f);
        setParameterValue (*processor, ParamIDs::stereo, 90.0f);
        setParameterValue (*processor, ParamIDs::mix, 60.0f);

        juce::MemoryBlock state;
        processor->getStateInformation (state);

        auto restored = std::make_unique<MyFirstVibratoAudioProcessor>();
        restored->setStateInformation (state.getData(), (int) state.getSize());

        const auto value = [&restored] (const char* parameterID)
        {
            return restored->getValueTreeState().getRawParameterValue (parameterID)->load();
        };

        check (std::abs (value (ParamIDs::rate) - 7.5f) < 1.0e-3f
                   && std::abs (value (ParamIDs::depth) - 12.5f) < 1.0e-3f
                   && std::abs (value (ParamIDs::stereo) - 90.0f) < 1.0e-3f
                   && std::abs (value (ParamIDs::mix) - 60.0f) < 1.0e-3f,
               "state save and restore keeps every parameter");
    }

    return report();
}
