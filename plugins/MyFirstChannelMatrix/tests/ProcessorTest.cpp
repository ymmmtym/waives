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
    constexpr double pi = 3.14159265358979323846;

    void setParameterValue (MyFirstChannelMatrixAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    float getParameterValue (MyFirstChannelMatrixAudioProcessor& processor, const char* parameterID)
    {
        return processor.getValueTreeState().getRawParameterValue (parameterID)->load();
    }

    void prepare (MyFirstChannelMatrixAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstChannelMatrixAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeTone (double frequency, double seconds,
                                       bool rightChannelSilent, float amplitude = 0.5f)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);

        if (rightChannelSilent)
            buffer.clear (1, 0, buffer.getNumSamples());

        return buffer;
    }

    // Single-bin DFT over the tail of the buffer, so the start-up transient of
    // the gain smoothing does not land in the measurement.
    double amplitudeAt (const juce::AudioBuffer<float>& buffer, int channel, double frequency)
    {
        const auto start = buffer.getNumSamples() / 4;
        const auto length = buffer.getNumSamples() - start;

        double real = 0.0, imaginary = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto phase = 2.0 * pi * frequency * (double) i / sampleRate;
            const auto value = (double) buffer.getSample (channel, start + i);
            real      += value * std::cos (phase);
            imaginary += value * std::sin (phase);
        }

        return 2.0 * std::sqrt (real * real + imaginary * imaginary) / (double) length;
    }

    float peakMagnitude (const juce::AudioBuffer<float>& buffer, int channel)
    {
        float peak = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            peak = juce::jmax (peak, std::abs (buffer.getSample (channel, i)));

        return peak;
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
    {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                if (! std::isfinite (buffer.getSample (channel, i)))
                    return false;

        return true;
    }

    // 20 * log10 (0.5), the gain that halves the level.
    constexpr float minusSixDb = -6.0206f;
}

//==============================================================================
int main()
{
    {
        // The factory setting has to be transparent: a matrix utility that
        // colours the signal when nothing is routed would be unusable.
        MyFirstChannelMatrixAudioProcessor processor;
        prepare (processor);

        auto input = makeTone (1000.0, 0.25, false);
        auto output = input;
        processAll (processor, output);

        check (buffersMatch (input, output, 1.0e-6f),
               "default matrix is a bit-exact pass-through");
    }

    {
        // Mono fold-down: 0.5 into both straight paths is the usual -6 dB sum.
        MyFirstChannelMatrixAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ll, minusSixDb);
        setParameterValue (processor, ParamIDs::rr, minusSixDb);
        setParameterValue (processor, ParamIDs::rl, minusSixDb);
        setParameterValue (processor, ParamIDs::lr, minusSixDb);
        prepare (processor);

        auto buffer = makeTone (1000.0, 0.5, true);
        processAll (processor, buffer);

        const auto left  = amplitudeAt (buffer, 0, 1000.0);
        const auto right = amplitudeAt (buffer, 1, 1000.0);

        check (std::abs (left - 0.25) < 0.01 && std::abs (right - 0.25) < 0.01,
               "mono fold-down puts half of a left-only tone in both channels");
    }

    {
        // Difference (side) extraction: invert the right input, then sum both
        // inputs into both outputs with 0.5 gain.
        MyFirstChannelMatrixAudioProcessor processor;
        setParameterValue (processor, ParamIDs::invertRight, 1.0f);

        for (auto* id : { ParamIDs::ll, ParamIDs::rl, ParamIDs::lr, ParamIDs::rr })
            setParameterValue (processor, id, minusSixDb);

        prepare (processor);

        auto buffer = makeTone (1000.0, 0.5, true);
        processAll (processor, buffer);

        const auto left  = amplitudeAt (buffer, 0, 1000.0);
        const auto right = amplitudeAt (buffer, 1, 1000.0);

        check (std::abs (left - 0.25) < 0.01 && std::abs (right - 0.25) < 0.01,
               "side extraction keeps a left-only tone in both channels");

        float maxDifference = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            maxDifference = juce::jmax (maxDifference,
                                        std::abs (buffer.getSample (0, i) - buffer.getSample (1, i)));

        check (maxDifference < 1.0e-6f, "side extraction leaves both channels identical");
    }

    {
        // Polarity on its own must not change the level, only the sign.
        MyFirstChannelMatrixAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::invertLeft, 1.0f);

        auto input = makeTone (1000.0, 0.25, true);
        auto buffer = input;
        processAll (processor, buffer);

        check (buffersMatch (input, buffer, 1.0e-6f) == false,
               "inverting the left input changes the left channel");
        check (std::abs (buffer.getSample (0, 100) + input.getSample (0, 100)) < 1.0e-6f,
               "inverting the left input flips its sign");
        check (std::abs (buffer.getSample (1, 100) - input.getSample (1, 100)) < 1.0e-6f,
               "inverting the left input leaves the right channel alone");
    }

    {
        // Both cross paths muted and both straight paths muted is silence.
        MyFirstChannelMatrixAudioProcessor processor;

        for (auto* id : { ParamIDs::ll, ParamIDs::lr, ParamIDs::rl, ParamIDs::rr })
            setParameterValue (processor, id, -60.0f);

        prepare (processor);

        auto buffer = makeTone (1000.0, 0.25, false);
        processAll (processor, buffer);

        check (peakMagnitude (buffer, 0) < 1.0e-7f && peakMagnitude (buffer, 1) < 1.0e-7f,
               "muting every matrix cell produces silence");
    }

    {
        // The output trim sits after the matrix.
        MyFirstChannelMatrixAudioProcessor processor;
        setParameterValue (processor, ParamIDs::output, minusSixDb);
        prepare (processor);

        auto buffer = makeTone (1000.0, 0.5, true);
        processAll (processor, buffer);

        const auto left = amplitudeAt (buffer, 0, 1000.0);

        check (std::abs (left - 0.25) < 0.01, "output trim halves the level at -6 dB");
    }

    {
        // Host bypass must return the input untouched, not a faded matrix.
        MyFirstChannelMatrixAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ll, -60.0f);
        setParameterValue (processor, ParamIDs::rr, -60.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto input = makeTone (440.0, 0.25, false);
        auto buffer = input;
        processAll (processor, buffer, true);

        check (buffersMatch (input, buffer, 1.0e-6f),
               "host bypass returns the input unchanged");
    }

    {
        // A mono buffer has no right channel to route into.
        MyFirstChannelMatrixAudioProcessor processor;
        prepare (processor, 1);

        juce::AudioBuffer<float> input (1, (int) (sampleRate * 0.25));
        fillWithSine (input, 1000.0, sampleRate);

        auto buffer = input;
        processAll (processor, buffer);

        check (buffersMatch (input, buffer, 1.0e-6f), "mono layout is a pass-through");
    }

    {
        // Silence and DC must not produce NaN or a runaway output.
        MyFirstChannelMatrixAudioProcessor processor;
        setParameterValue (processor, ParamIDs::ll, 12.0f);
        setParameterValue (processor, ParamIDs::rr, 12.0f);
        prepare (processor);

        juce::AudioBuffer<float> silence (2, (int) (sampleRate * 0.1));
        silence.clear();
        processAll (processor, silence);

        check (peakMagnitude (silence, 0) < 1.0e-7f && allFinite (silence),
               "silence in stays silent out");

        juce::AudioBuffer<float> dc (2, (int) (sampleRate * 0.1));
        dc.clear();

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < dc.getNumSamples(); ++i)
                dc.setSample (channel, i, 0.5f);

        processAll (processor, dc);

        check (allFinite (dc) && peakMagnitude (dc, 0) < 4.0f,
               "a DC input stays finite at +12 dB");
    }

    {
        // Session round-trip: the matrix must come back exactly as it was set.
        MyFirstChannelMatrixAudioProcessor processor;
        prepare (processor);
        setParameterValue (processor, ParamIDs::ll, -12.0f);
        setParameterValue (processor, ParamIDs::rl, -6.0f);
        setParameterValue (processor, ParamIDs::output, -3.0f);
        setParameterValue (processor, ParamIDs::invertRight, 1.0f);

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        MyFirstChannelMatrixAudioProcessor restored;
        prepare (restored);
        restored.setStateInformation (state.getData(), (int) state.getSize());

        check (std::abs (getParameterValue (restored, ParamIDs::ll) + 12.0f) < 0.11f
               && std::abs (getParameterValue (restored, ParamIDs::rl) + 6.0f) < 0.11f
               && std::abs (getParameterValue (restored, ParamIDs::output) + 3.0f) < 0.11f,
               "matrix gains survive a session round-trip");
        check (getParameterValue (restored, ParamIDs::invertRight) > 0.5f,
               "polarity survives a session round-trip");
    }

    return report();
}
