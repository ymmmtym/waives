#include "PluginProcessor.h"

#include "TestUtilities.h"

#include <cmath>
#include <functional>
#include <vector>

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;

    using Processor = MyFirstFormantShifterAudioProcessor;

    void setParameter (Processor& processor, const char* id, float value)
    {
        if (auto* parameter = processor.getValueTreeState().getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    struct Rendered
    {
        juce::AudioBuffer<float> input;
        juce::AudioBuffer<float> output;
    };

    /** Plays `source` through the processor block by block and returns both. */
    Rendered render (Processor& processor, int numSamples,
                     const std::function<float (int channel, int index)>& source,
                     bool hostBypass = false)
    {
        Rendered result;
        result.input.setSize (2, numSamples);
        result.output.setSize (2, numSamples);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < numSamples; ++i)
                result.input.setSample (channel, i, source (channel, i));

        juce::AudioBuffer<float> block (2, blockSize);
        juce::MidiBuffer midi;

        for (int position = 0; position < numSamples; position += blockSize)
        {
            const auto length = juce::jmin (blockSize, numSamples - position);

            for (int channel = 0; channel < 2; ++channel)
                block.copyFrom (channel, 0, result.input, channel, position, length);

            if (length < blockSize)
                block.clear (length, blockSize - length);

            if (hostBypass)
                processor.processBlockBypassed (block, midi);
            else
                processor.processBlock (block, midi);

            for (int channel = 0; channel < 2; ++channel)
                result.output.copyFrom (channel, position, block, channel, 0, length);
        }

        return result;
    }

    /** Compares the output against the input delayed by `latency` samples. */
    bool matchesDelayedInput (const Rendered& rendered, int latency, int from, float tolerance)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto* in  = rendered.input.getReadPointer (channel);
            const auto* out = rendered.output.getReadPointer (channel);

            for (int i = from; i < rendered.input.getNumSamples(); ++i)
            {
                if (! std::isfinite (out[i]))
                    return false;

                if (std::abs (out[i] - in[i - latency]) > tolerance)
                    return false;
            }
        }

        return true;
    }

    /** Hann-windowed Goertzel power at one frequency. */
    double goertzelPower (const float* samples, int numSamples, double frequency)
    {
        const auto omega = 2.0 * juce::MathConstants<double>::pi * frequency / sampleRate;
        const auto coefficient = 2.0 * std::cos (omega);

        double s1 = 0.0;
        double s2 = 0.0;

        for (int i = 0; i < numSamples; ++i)
        {
            const auto window = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                      * (double) i / (double) (numSamples - 1));
            const auto s0 = (double) samples[i] * window + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }

        return s1 * s1 + s2 * s2 - coefficient * s1 * s2;
    }

    /** Total harmonic energy inside a band, at the harmonics of 100 Hz. */
    double bandEnergy (const float* samples, int numSamples, double low, double high)
    {
        double total = 0.0;

        for (double frequency = 100.0; frequency <= 6000.0; frequency += 100.0)
            if (frequency >= low && frequency <= high)
                total += goertzelPower (samples, numSamples, frequency);

        return total;
    }

    /** A vowel-like source: 100 Hz harmonics shaped by two formants. */
    float vowel (int index)
    {
        constexpr double fundamental = 100.0;
        constexpr int maxHarmonic = 60;

        double value = 0.0;

        for (int harmonic = 1; harmonic <= maxHarmonic; ++harmonic)
        {
            const auto frequency = fundamental * harmonic;
            const auto first  = std::exp (-0.5 * std::pow ((frequency - 700.0) / 120.0, 2.0));
            const auto second = 0.8 * std::exp (-0.5 * std::pow ((frequency - 1200.0) / 160.0, 2.0));
            const auto amplitude = first + second;

            if (amplitude < 1.0e-4)
                continue;

            const auto phase = 2.0 * juce::MathConstants<double>::pi * frequency
                               * (double) index / sampleRate;

            value += amplitude * std::sin (phase + 0.37 * harmonic);
        }

        return (float) (0.08 * value);
    }

    double rms (const juce::AudioBuffer<float>& buffer, int channel, int from)
    {
        double total = 0.0;
        const auto* samples = buffer.getReadPointer (channel);

        for (int i = from; i < buffer.getNumSamples(); ++i)
            total += (double) samples[i] * (double) samples[i];

        return std::sqrt (total / (double) (buffer.getNumSamples() - from));
    }
}

int main()
{
    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        waives::test::check (processor.getLatencySamples() == Processor::latencySamples,
                             "the reported latency matches the STFT frame the dry path uses");

        // SHIFT = 0 must be a transparent delay: the warped magnitude of a bin
        // is the bin itself, and every phase is untouched.
        setParameter (processor, ParamIDs::shift, 0.0f);
        setParameter (processor, ParamIDs::mix, 100.0f);

        const auto rendered = render (processor, 24000, [] (int channel, int index)
        {
            return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                            * (440.0 + 110.0 * channel) * index / sampleRate);
        });

        waives::test::check (matchesDelayedInput (rendered, Processor::latencySamples, 8192, 1.0e-4f),
                             "0 st with MIX at 100 % reconstructs the input delayed by the latency");
    }

    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        // Half wet: the dry copy has to carry exactly the STFT delay, otherwise
        // the two paths comb instead of summing to the same signal.
        setParameter (processor, ParamIDs::shift, 0.0f);
        setParameter (processor, ParamIDs::mix, 50.0f);

        const auto rendered = render (processor, 24000, [] (int, int index)
        {
            return 0.4f * (float) std::sin (2.0 * juce::MathConstants<double>::pi
                                            * 1000.0 * index / sampleRate);
        });

        waives::test::check (matchesDelayedInput (rendered, Processor::latencySamples, 8192, 1.0e-4f),
                             "MIX at 50 % with no shift sums to the same delayed signal (no comb)");
    }

    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameter (processor, ParamIDs::mix, 100.0f);
        setParameter (processor, ParamIDs::shift, 12.0f);

        const auto rendered = render (processor, 48000, [] (int, int index) { return vowel (index); });

        const auto* inputSamples  = rendered.input.getReadPointer (0);
        const auto* outputSamples = rendered.output.getReadPointer (0);

        const auto measureFrom = 12000;
        const auto measureLength = 24000;

        const auto inputLow  = bandEnergy (inputSamples + measureFrom, measureLength, 400.0, 900.0);
        const auto inputHigh = bandEnergy (inputSamples + measureFrom, measureLength, 1300.0, 2000.0);

        const auto outputLow  = bandEnergy (outputSamples + measureFrom, measureLength, 400.0, 900.0);
        const auto outputHigh = bandEnergy (outputSamples + measureFrom, measureLength, 1300.0, 2000.0);

        waives::test::check (inputHigh < inputLow * 0.5,
                             "the source really is a vowel with its first formant at 700 Hz");

        // An octave up moves the 700 Hz formant to 1400 Hz, so the high band
        // has to gain on the low band by a wide margin.
        waives::test::check (outputHigh > outputLow * 4.0 * (inputHigh / inputLow),
                             "+12 st moves the formant energy an octave up");

        const auto levelChange = 20.0 * std::log10 (juce::jmax (1.0e-9, rms (rendered.output, 0, measureFrom))
                                                    / juce::jmax (1.0e-9, rms (rendered.input, 0, measureFrom)));

        waives::test::check (std::abs (levelChange) < 6.0,
                             "+12 st keeps the output level within 6 dB of the input");
    }

    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameter (processor, ParamIDs::mix, 100.0f);
        setParameter (processor, ParamIDs::shift, -12.0f);

        const auto rendered = render (processor, 48000, [] (int, int index) { return vowel (index); });

        const auto* inputSamples  = rendered.input.getReadPointer (0);
        const auto* outputSamples = rendered.output.getReadPointer (0);

        const auto measureFrom = 12000;
        const auto measureLength = 24000;

        const auto inputLow  = bandEnergy (inputSamples + measureFrom, measureLength, 400.0, 900.0);
        const auto inputHigh = bandEnergy (inputSamples + measureFrom, measureLength, 1300.0, 2000.0);

        const auto outputLow  = bandEnergy (outputSamples + measureFrom, measureLength, 400.0, 900.0);
        const auto outputHigh = bandEnergy (outputSamples + measureFrom, measureLength, 1300.0, 2000.0);

        // An octave down pulls the 1200 Hz formant into the low band, so the
        // low band has to gain on the high band.
        waives::test::check (outputLow > outputHigh * 4.0 * (inputLow / inputHigh),
                             "-12 st moves the formant energy an octave down");
    }

    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameter (processor, ParamIDs::shift, 7.0f);
        setParameter (processor, ParamIDs::mix, 100.0f);

        // The host bypass path has to stay latency-matched, so the output is the
        // delayed input and not the raw input.
        const auto rendered = render (processor, 24000, [] (int channel, int index)
        {
            return 0.3f * (float) std::sin (0.031f * (float) (index + 11 * channel));
        }, true);

        waives::test::check (matchesDelayedInput (rendered, Processor::latencySamples, 8192, 1.0e-6f),
                             "processBlockBypassed() returns the input delayed by the reported latency");
    }

    //--------------------------------------------------------------------------
    {
        Processor processor;
        processor.setPlayConfigDetails (2, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);

        setParameter (processor, ParamIDs::shift, 24.0f);
        setParameter (processor, ParamIDs::mix, 100.0f);

        const auto silent = render (processor, 4800, [] (int, int) { return 0.0f; });
        bool allSilent = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < silent.output.getNumSamples(); ++i)
                if (std::abs (silent.output.getSample (channel, i)) > 0.0f)
                    allSilent = false;

        waives::test::check (allSilent, "silence in stays silence out");

        const auto hot = render (processor, 4800, [] (int, int index)
        {
            return 1.5f * (float) std::sin (0.21 * index);
        });

        bool finite = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < hot.output.getNumSamples(); ++i)
                if (! std::isfinite (hot.output.getSample (channel, i)))
                    finite = false;

        waives::test::check (finite, "a hot input does not produce NaN or infinity");

        // Mono layouts are supported by the same code path.
        Processor mono;
        mono.setPlayConfigDetails (1, 1, sampleRate, blockSize);
        mono.setBusesLayout (waives::test::makeLayout (juce::AudioChannelSet::mono(),
                                                      juce::AudioChannelSet::mono()));
        mono.prepareToPlay (sampleRate, blockSize);

        juce::AudioBuffer<float> monoBuffer (1, blockSize);
        waives::test::fillWithSine (monoBuffer, 220.0, sampleRate);
        juce::MidiBuffer midi;
        mono.processBlock (monoBuffer, midi);

        bool monoFinite = true;

        for (int i = 0; i < blockSize; ++i)
            if (! std::isfinite (monoBuffer.getSample (0, i)))
                monoFinite = false;

        waives::test::check (monoFinite, "a mono layout processes without producing NaN");
    }

    return waives::test::report();
}
