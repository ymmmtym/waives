// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    void setParameterValue (MyFirstSubBassAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSubBassAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstSubBassAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude,
                                       double rate = sampleRate)
    {
        juce::AudioBuffer<float> buffer (2, (int) (rate * seconds));
        fillWithSine (buffer, frequency, rate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // Goertzel: the amplitude of one bin, measured over the samples from
    // `start` to the end of the buffer. Far cheaper than an FFT and enough to
    // prove which octave the sub landed in.
    double toneAmplitude (const juce::AudioBuffer<float>& buffer, int channel,
                          double frequency, double rate, int start)
    {
        const auto length = buffer.getNumSamples() - start;

        if (length <= 0)
            return 0.0;

        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / rate;
        const auto coefficient = 2.0 * std::cos (omega);

        double previous = 0.0;
        double beforePrevious = 0.0;

        for (int i = start; i < buffer.getNumSamples(); ++i)
        {
            const auto current = (double) buffer.getSample (channel, i)
                                 + coefficient * previous - beforePrevious;
            beforePrevious = previous;
            previous = current;
        }

        const auto real = previous - beforePrevious * std::cos (omega);
        const auto imaginary = beforePrevious * std::sin (omega);

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    // Runs a tone through a freshly prepared processor and returns the buffer.
    juce::AudioBuffer<float> runTone (float focus, float level, float mix,
                                      double inputFrequency, float inputAmplitude = 0.5f,
                                      double seconds = 0.6)
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, focus);
        setParameterValue (processor, ParamIDs::level, level);
        setParameterValue (processor, ParamIDs::mix, mix);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (inputFrequency, seconds, inputAmplitude);
        processAll (processor, buffer);

        return buffer;
    }

    // Measurement window starts at 0.3 s so the 20 ms smoothing and the gate
    // ramp have both settled.
    constexpr int measurementStart = (int) (sampleRate * 0.3);
}

int main()
{
    //==========================================================================
    // Mix at 0 % adds nothing at all.
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, 100.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (100.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "Mix 0 % is a bit-exact pass-through");
    }

    //==========================================================================
    // A 100 Hz tone gets a 50 Hz sub an octave below it.
    {
        const auto processed = runTone (100.0f, 0.0f, 100.0f, 100.0);

        const auto sub      = toneAmplitude (processed, 0, 50.0, sampleRate, measurementStart);
        const auto original = toneAmplitude (processed, 0, 100.0, sampleRate, measurementStart);

        check (sub > 0.3, "a 100 Hz tone produces a strong 50 Hz sub");
        check (std::abs (original - 0.5) < 0.05, "the dry tone is left at its original level");
        check (sub < 3.0, "the generated sub stays finite and bounded");
    }

    //==========================================================================
    // The sub tracks the input by exactly one octave.
    {
        const auto processed = runTone (120.0f, 0.0f, 100.0f, 200.0);

        const auto sub = toneAmplitude (processed, 0, 100.0, sampleRate, measurementStart);

        check (sub > 0.2, "a 200 Hz tone produces a 100 Hz sub");
    }

    //==========================================================================
    // Both channels get their own flip-flop.
    {
        const auto processed = runTone (100.0f, 0.0f, 100.0f, 100.0);

        check (toneAmplitude (processed, 1, 50.0, sampleRate, measurementStart) > 0.3,
               "the right channel generates a sub too");
    }

    //==========================================================================
    // The level control scales the sub, not the dry signal.
    {
        const auto loud = runTone (100.0f, 0.0f, 100.0f, 100.0);
        const auto quiet = runTone (100.0f, -20.0f, 100.0f, 100.0);

        const auto loudSub  = toneAmplitude (loud, 0, 50.0, sampleRate, measurementStart);
        const auto quietSub = toneAmplitude (quiet, 0, 50.0, sampleRate, measurementStart);
        const auto ratio    = loudSub / juce::jmax (1.0e-6, quietSub);

        check (ratio > 7.0 && ratio < 13.0, "-20 dB on the sub level is a factor of ten");
        check (std::abs (toneAmplitude (quiet, 0, 100.0, sampleRate, measurementStart) - 0.5) < 0.05,
               "the sub level leaves the dry tone alone");
    }

    //==========================================================================
    // Focus decides how much of the generated sub survives the output filter.
    {
        const auto open   = runTone (100.0f, 0.0f, 100.0f, 200.0);
        const auto closed = runTone (40.0f, 0.0f, 100.0f, 200.0);

        const auto openSub   = toneAmplitude (open, 0, 100.0, sampleRate, measurementStart);
        const auto closedSub = toneAmplitude (closed, 0, 100.0, sampleRate, measurementStart);

        check (closedSub < 0.4 * openSub, "a lower focus keeps the sub out of the output");
    }

    //==========================================================================
    // Content far above the focus range does not add audible sub content.
    {
        const auto processed = runTone (100.0f, 0.0f, 100.0f, 1000.0);

        check (toneAmplitude (processed, 0, 500.0, sampleRate, measurementStart) < 0.05,
               "a 1 kHz tone produces no 500 Hz sub");
        check (std::abs (toneAmplitude (processed, 0, 1000.0, sampleRate, measurementStart) - 0.5) < 0.05,
               "the 1 kHz tone itself passes through unchanged");
    }

    //==========================================================================
    // Both bypass routes end up as a bit-exact pass-through.
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, 100.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        // The first buffer carries the 20 ms fade out of the sub.
        auto settling = makeSine (100.0, 0.5, 0.5f);
        processAll (processor, settling);

        auto buffer = makeSine (100.0, 0.5, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (buffer, reference),
               "the bypass parameter leaves the signal untouched");

        MyFirstSubBassAudioProcessor hostBypassed;
        setParameterValue (hostBypassed, ParamIDs::focus, 100.0f);
        setParameterValue (hostBypassed, ParamIDs::level, 0.0f);
        setParameterValue (hostBypassed, ParamIDs::mix, 100.0f);
        setParameterValue (hostBypassed, ParamIDs::bypass, 0.0f);

        prepare (hostBypassed);

        auto hostSettling = makeSine (100.0, 0.5, 0.5f);
        processAll (hostBypassed, hostSettling, true);

        auto hostBuffer = makeSine (100.0, 0.5, 0.5f);
        const auto hostReference = hostBuffer;
        processAll (hostBypassed, hostBuffer, true);

        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() leaves the signal untouched");
    }

    //==========================================================================
    // Silence in stays silent: the held flip-flop polarity must not leak DC.
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, 80.0f);
        setParameterValue (processor, ParamIDs::level, 6.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();

        processAll (processor, buffer);

        juce::AudioBuffer<float> silence (2, buffer.getNumSamples());
        silence.clear();

        check (buffersMatch (buffer, silence),
               "silence in stays silent out");
    }

    //==========================================================================
    // The generated sub has no DC offset of its own.
    {
        const auto processed = runTone (100.0f, 0.0f, 100.0f, 100.0);

        double sum = 0.0;
        const auto length = processed.getNumSamples() - measurementStart;

        for (int i = measurementStart; i < processed.getNumSamples(); ++i)
            sum += (double) processed.getSample (0, i);

        check (std::abs (sum / (double) length) < 0.01, "the output stays free of DC offset");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, 100.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.6));
        fillWithSine (buffer, 100.0, sampleRate);
        buffer.applyGain (0.5f);

        processAll (processor, buffer);

        check (toneAmplitude (buffer, 0, 50.0, sampleRate, measurementStart) > 0.3,
               "mono input gets a sub as well");
    }

    //==========================================================================
    // The filters follow the session sample rate.
    {
        MyFirstSubBassAudioProcessor processor;
        setParameterValue (processor, ParamIDs::focus, 100.0f);
        setParameterValue (processor, ParamIDs::level, 0.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);

        prepare (processor, 96000.0);

        juce::AudioBuffer<float> buffer (2, (int) (96000.0 * 0.6));
        fillWithSine (buffer, 100.0, 96000.0);
        buffer.applyGain (0.5f);

        processAll (processor, buffer);

        check (toneAmplitude (buffer, 0, 50.0, 96000.0, (int) (96000.0 * 0.3)) > 0.3,
               "the sub is generated at 96 kHz too");
    }

    return report();
}
