// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <cstdint>
#include <memory>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstFeedbackSuppressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstFeedbackSuppressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstFeedbackSuppressorAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeTone (double frequency, double seconds, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    juce::AudioBuffer<float> makeSilence (double seconds)
    {
        return { 2, (int) (sampleRate * seconds) };
    }

    // Deterministic xorshift noise: no shared state and the same buffer on
    // every run, so a false detection would fail the same way each time.
    juce::AudioBuffer<float> makeNoise (double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));

        std::uint32_t state = 0x1234567u;

        for (int channel = 0; channel < 2; ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;

                samples[i] = amplitude * ((float) (std::int32_t) state * 4.656613e-10f);
            }
        }

        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (0, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }
}

int main()
{
    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);
        check (processor.getLatencySamples() == 0,
               "the suppressor reports zero latency");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        auto input = makeTone (1000.0, 0.5);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 0.0f),
               "the bypass parameter is a bit-exact pass-through");
        check (processor.getActiveNotchCount() == 0,
               "bypass leaves no notch behind");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);

        auto input = makeTone (1000.0, 0.5);
        auto output = input;
        processAll (processor, output, true);

        check (buffersMatch (input, output, 0.0f),
               "processBlockBypassed() is a bit-exact pass-through");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);

        auto input = makeTone (1000.0, 1.2);
        auto output = input;
        processAll (processor, output);

        const auto window = (int) (sampleRate * 0.4);
        const auto start = output.getNumSamples() - window;

        const auto before = rmsDb (input, start, window);
        const auto after  = rmsDb (output, start, window);

        check (after < before - 20.0,
               "a sustained 1 kHz tone is notched by at least 20 dB");
        check (processor.getActiveNotchCount() >= 1,
               "the detector reports at least one notch");
        check (std::abs (processor.getDetectedFrequency() - 1000.0f) < 20.0f,
               "the detected frequency lands on the tone");
        check (processor.getNotchFrequency (0) > 0.0f
                   && std::abs (processor.getNotchFrequency (0) - 1000.0f) < 20.0f,
               "the notch sits on the detected frequency");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::depth, 0.0f);

        auto input = makeTone (1000.0, 0.8);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-6f),
               "depth 0 % leaves the signal untouched");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);

        auto input = makeNoise (1.0, 0.02f);
        auto output = input;
        processAll (processor, output);

        const auto before = rmsDb (input, 0, input.getNumSamples());
        const auto after  = rmsDb (output, 0, output.getNumSamples());

        check (processor.getActiveNotchCount() == 0,
               "broadband noise below the detector floor is not notched");
        check (std::abs (after - before) < 0.2,
               "broadband noise keeps its level");
    }

    {
        // A howl that stops should release after the hold time, so the same
        // frequency is transparent again when it comes back.
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::hold, 0.1f);

        auto first = makeTone (1000.0, 0.8);
        processAll (processor, first);

        auto gap = makeSilence (0.5);
        processAll (processor, gap);

        auto again = makeTone (1000.0, 0.06);
        auto output = again;
        processAll (processor, output);

        const auto window = (int) (sampleRate * 0.04);
        const auto before = rmsDb (again, 0, window);
        const auto after  = rmsDb (output, 0, window);

        check (std::abs (after - before) < 0.5,
               "a released notch no longer touches the same frequency");
        check (processor.getActiveNotchCount() == 0,
               "the notch bank is empty after the hold time");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor, 1);

        auto input = makeTone (1000.0, 1.2);
        juce::AudioBuffer<float> mono (1, input.getNumSamples());
        mono.copyFrom (0, 0, input, 0, 0, input.getNumSamples());

        auto output = mono;
        processAll (processor, output);

        const auto window = (int) (sampleRate * 0.4);
        const auto start = output.getNumSamples() - window;

        check (std::isfinite (output.getSample (0, start))
                   && rmsDb (output, start, window) < rmsDb (mono, start, window) - 20.0,
               "a mono buffer is notched without a crash");
    }

    {
        MyFirstFeedbackSuppressorAudioProcessor processor;
        prepare (processor);

        setParameterValue (processor, ParamIDs::sensitivity, 9.0f);
        setParameterValue (processor, ParamIDs::width, 20.0f);
        setParameterValue (processor, ParamIDs::notches, 2.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstFeedbackSuppressorAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        const auto& tree = restored.getValueTreeState();
        const auto sensitivity = tree.getRawParameterValue (ParamIDs::sensitivity)->load();
        const auto width = tree.getRawParameterValue (ParamIDs::width)->load();
        const auto notches = tree.getRawParameterValue (ParamIDs::notches)->load();

        check (std::abs (sensitivity - 9.0f) < 0.01f
                   && std::abs (width - 20.0f) < 0.1f
                   && std::abs (notches - 2.0f) < 0.01f,
               "the state round-trips through the session XML");
    }

    return report();
}
