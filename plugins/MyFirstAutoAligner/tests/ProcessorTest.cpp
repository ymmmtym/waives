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

    void setParameterValue (MyFirstAutoAlignerAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstAutoAlignerAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstAutoAlignerAudioProcessor& processor,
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

    /** Deterministic band-limited noise on the left channel. White noise would
        make the interpolated delay audible as a difference between the two
        channels; a low-passed source keeps that error far below the tolerance. */
    juce::AudioBuffer<float> makeNoise (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        juce::Random random (0x51ab1e);
        auto* left = buffer.getWritePointer (0);

        float state = 0.0f;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            state += 0.0637f * (random.nextFloat() * 1.4f - 0.7f - state);
            left[i] = state;
        }

        return buffer;
    }

    /** Copies the left channel into the right one, delayed by delaySamples. */
    void copyLeftToRight (juce::AudioBuffer<float>& buffer, int delaySamples, float gain = 1.0f)
    {
        const auto* source = buffer.getReadPointer (0);
        auto* destination = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            destination[i] = i >= delaySamples ? source[i - delaySamples] * gain : 0.0f;
    }

    double channelCorrelation (const juce::AudioBuffer<float>& buffer, int startSample)
    {
        const auto* left = buffer.getReadPointer (0);
        const auto* right = buffer.getReadPointer (1);

        double dot = 0.0;
        double energyLeft = 0.0;
        double energyRight = 0.0;

        for (int i = startSample; i < buffer.getNumSamples(); ++i)
        {
            dot += (double) left[i] * (double) right[i];
            energyLeft += (double) left[i] * (double) left[i];
            energyRight += (double) right[i] * (double) right[i];
        }

        if (energyLeft < 1.0e-12 || energyRight < 1.0e-12)
            return 0.0;

        return dot / std::sqrt (energyLeft * energyRight);
    }

    int peakIndex (const juce::AudioBuffer<float>& buffer, int channel)
    {
        const auto* samples = buffer.getReadPointer (channel);
        int index = 0;

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (samples[i]) > std::abs (samples[index]))
                index = i;

        return index;
    }
}

int main()
{
    // An already aligned pair is passed through unchanged and reports no offset.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeNoise (1.0);
        copyLeftToRight (buffer, 0);

        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (reference, buffer, 1.0e-3f),
               "aligned input is passed through untouched");
        check (std::abs (processor.getDetectedDelayMs()) < 0.01,
               "aligned input reports a zero offset");
        check (processor.getCorrelation() > 0.99f,
               "aligned input reports a high positive correlation");
    }

    // A right channel that arrives 128 samples late is measured and the left
    // channel is delayed to match it.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeNoise (1.0);
        copyLeftToRight (buffer, 128);
        processAll (processor, buffer);

        const auto expectedMs = 128.0 * 1000.0 / sampleRate;
        check (std::abs (processor.getDetectedDelayMs() - expectedMs) < 0.05,
               "a 128 sample offset on the right channel is measured");
        check (channelCorrelation (buffer, buffer.getNumSamples() - 4096) > 0.99,
               "the delayed channel is aligned at the output");
    }

    // A right channel that arrives early delays the right channel instead.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeNoise (1.0);
        const auto* source = buffer.getReadPointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            right[i] = i + 96 < buffer.getNumSamples() ? source[i + 96] : 0.0f;

        processAll (processor, buffer);

        const auto expectedMs = -96.0 * 1000.0 / sampleRate;
        check (std::abs (processor.getDetectedDelayMs() - expectedMs) < 0.05,
               "an early right channel is reported as a negative offset");
        check (channelCorrelation (buffer, buffer.getNumSamples() - 4096) > 0.99,
               "the early channel is aligned at the output");
    }

    // Auto polarity: an inverted right channel is flipped back.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeNoise (1.0);
        copyLeftToRight (buffer, 0, -1.0f);
        processAll (processor, buffer);

        check (processor.getCorrelation() < -0.99f,
               "an inverted right channel reports a negative correlation");
        check (channelCorrelation (buffer, buffer.getNumSamples() - 4096) > 0.99,
               "auto polarity flips an inverted right channel");
    }

    // Normal polarity leaves the inversion alone.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::polarity,
                           (float) MyFirstAutoAlignerAudioProcessor::polarityNormal);
        prepare (processor);

        auto buffer = makeNoise (1.0);
        copyLeftToRight (buffer, 0, -1.0f);
        processAll (processor, buffer);

        check (channelCorrelation (buffer, buffer.getNumSamples() - 4096) < -0.99,
               "normal polarity keeps an inverted right channel inverted");
    }

    // Invert polarity flips an aligned pair on request.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::polarity,
                           (float) MyFirstAutoAlignerAudioProcessor::polarityInvert);
        prepare (processor);

        auto buffer = makeNoise (1.0);
        copyLeftToRight (buffer, 0);
        processAll (processor, buffer);

        check (channelCorrelation (buffer, buffer.getNumSamples() - 4096) < -0.99,
               "invert polarity flips the right channel");
    }

    // With auto off the manual trim is the only correction. 1 ms at 48 kHz is
    // 48 samples, so an impulse at 1000 lands at 1048 on the right.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        setParameterValue (processor, ParamIDs::autoAlign, 0.0f);
        setParameterValue (processor, ParamIDs::polarity,
                           (float) MyFirstAutoAlignerAudioProcessor::polarityNormal);
        setParameterValue (processor, ParamIDs::trim, 1.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, 2048);
        buffer.clear();
        buffer.setSample (0, 1000, 1.0f);

        processAll (processor, buffer);

        check (peakIndex (buffer, 1) == 1048,
               "a positive trim delays the right channel by the set amount");
        check (peakIndex (buffer, 0) == 1000,
               "a positive trim leaves the left channel alone");
        check (std::abs (processor.getDetectedDelayMs()) < 1.0e-6,
               "auto off stops measuring");
    }

    // Host bypass is the untouched input, even with a measurement pending.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        auto buffer = makeNoise (0.5);
        copyLeftToRight (buffer, 128);

        auto reference = buffer;
        processAll (processor, buffer, true);

        check (buffersMatch (reference, buffer, 0.0f),
               "host bypass returns the input bit-exactly");
    }

    // A mono stream has nothing to align against and is passed through.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, 1024);
        fillWithSine (buffer, 440.0, sampleRate);

        auto reference = buffer;
        processAll (processor, buffer);

        check (buffersMatch (reference, buffer, 0.0f),
               "mono input is passed through unchanged");
    }

    // Silence must not poison the measurement or produce a non-finite sample.
    {
        MyFirstAutoAlignerAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        processAll (processor, buffer);

        check (buffersMatch (juce::AudioBuffer<float> (2, buffer.getNumSamples()), buffer, 0.0f),
               "silence stays silent and finite");
        check (std::abs (processor.getCorrelation()) < 1.0e-6f,
               "silence is not accepted as a measurement");
    }

    return report();
}
