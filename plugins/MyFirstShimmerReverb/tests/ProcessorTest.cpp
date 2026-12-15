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

    void setParameterValue (MyFirstShimmerReverbAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstShimmerReverbAudioProcessor& processor,
                  int numChannels = 2)
    {
        processor.setPlayConfigDetails (numChannels, numChannels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstShimmerReverbAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeImpulse (double seconds)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);
        buffer.setSample (1, 0, 1.0f);
        return buffer;
    }

    // Deterministic white noise so a stability failure can be reproduced.
    juce::AudioBuffer<float> makeNoise (double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        std::uint32_t state = 0x12345678u;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;

                const auto value = (float) ((state & 0xffffu) / 32768.0 - 1.0);
                samples[i] = amplitude * value;
            }
        }

        return buffer;
    }

    double rmsDb (const juce::AudioBuffer<float>& buffer, int channel, int start, int length)
    {
        double sum = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto value = (double) buffer.getSample (channel, start + i);
            sum += value * value;
        }

        return juce::Decibels::gainToDecibels (std::sqrt (sum / (double) length), -120.0);
    }

    float peak (const juce::AudioBuffer<float>& buffer)
    {
        return buffer.getMagnitude (0, buffer.getNumSamples());
    }

    bool allFinite (const juce::AudioBuffer<float>& buffer)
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

    double peakDifference (const juce::AudioBuffer<float>& a,
                           const juce::AudioBuffer<float>& b)
    {
        double maximum = 0.0;

        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            for (int i = 0; i < a.getNumSamples(); ++i)
                maximum = juce::jmax (maximum, std::abs ((double) a.getSample (channel, i)
                                                         - (double) b.getSample (channel, i)));
        }

        return maximum;
    }
}

int main()
{
    //==========================================================================
    // Mix 0 % is the dry signal, even while the network is running.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "mix 0 % returns the dry signal unchanged");
    }

    //==========================================================================
    // The bypass parameter is its own path and must also be bit-exact.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "the bypass parameter returns the dry signal");
    }

    //==========================================================================
    // The host bypass path crossfades to the dry signal within 20 ms.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        prepare (processor);

        auto warmup = makeSine (440.0, 0.2);
        processAll (processor, warmup);

        auto buffer = makeSine (440.0, 0.5);
        const auto reference = buffer;

        processAll (processor, buffer, true);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;

        const auto difference = std::abs (rmsDb (buffer, 0, start, length)
                                          - rmsDb (reference, 0, start, length));

        check (difference < 0.01, "processBlockBypassed crossfades to the dry signal");
    }

    //==========================================================================
    // An impulse at 100 % wet leaves an audible, finite tail.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::damping, 40.0f);
        setParameterValue (processor, ParamIDs::shimmer, 50.0f);
        prepare (processor);

        auto buffer = makeImpulse (1.0);
        processAll (processor, buffer);

        const auto tailStart = (int) (sampleRate * 0.2);
        const auto tailLength = (int) (sampleRate * 0.3);

        check (rmsDb (buffer, 0, tailStart, tailLength) > -80.0,
               "an impulse leaves a reverb tail after 200 ms");
        check (allFinite (buffer) && peak (buffer) < 4.0f,
               "the wet output stays finite and bounded");
    }

    //==========================================================================
    // Decay controls the tail length.
    {
        MyFirstShimmerReverbAudioProcessor longDecay;
        MyFirstShimmerReverbAudioProcessor shortDecay;

        for (auto* processor : { &longDecay, &shortDecay })
        {
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::predelay, 0.0f);
            setParameterValue (*processor, ParamIDs::shimmer, 0.0f);
            setParameterValue (*processor, ParamIDs::damping, 40.0f);
        }

        setParameterValue (longDecay, ParamIDs::decay, 8.0f);
        setParameterValue (shortDecay, ParamIDs::decay, 0.4f);

        for (auto* processor : { &longDecay, &shortDecay })
            prepare (*processor);

        auto longBuffer = makeImpulse (1.0);
        auto shortBuffer = makeImpulse (1.0);

        processAll (longDecay, longBuffer);
        processAll (shortDecay, shortBuffer);

        const auto start = (int) (sampleRate * 0.5);
        const auto length = (int) (sampleRate * 0.4);

        const auto longTail = rmsDb (longBuffer, 0, start, length);
        const auto shortTail = rmsDb (shortBuffer, 0, start, length);

        check (longTail > shortTail + 20.0, "a longer decay leaves a louder tail");
    }

    //==========================================================================
    // Pre-delay holds the wet signal back, so the first 130 ms stay silent.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 150.0f);
        setParameterValue (processor, ParamIDs::decay, 2.0f);
        setParameterValue (processor, ParamIDs::shimmer, 0.0f);
        prepare (processor);

        auto buffer = makeImpulse (1.0);
        processAll (processor, buffer);

        const auto before = (int) (sampleRate * 0.13);
        const auto after = (int) (sampleRate * 0.2);

        check (rmsDb (buffer, 0, 0, before) < -100.0,
               "pre-delay keeps the wet signal silent before 130 ms");
        check (rmsDb (buffer, 0, after, (int) (sampleRate * 0.4)) > -80.0,
               "the reverb starts after the pre-delay");
    }

    //==========================================================================
    // Shimmer changes the tail: the octave-up feedback must not be a no-op.
    {
        MyFirstShimmerReverbAudioProcessor plain;
        MyFirstShimmerReverbAudioProcessor shimmering;

        for (auto* processor : { &plain, &shimmering })
        {
            setParameterValue (*processor, ParamIDs::mix, 100.0f);
            setParameterValue (*processor, ParamIDs::predelay, 0.0f);
            setParameterValue (*processor, ParamIDs::decay, 3.0f);
            setParameterValue (*processor, ParamIDs::damping, 20.0f);
        }

        setParameterValue (plain, ParamIDs::shimmer, 0.0f);
        setParameterValue (shimmering, ParamIDs::shimmer, 100.0f);

        prepare (plain);
        prepare (shimmering);

        auto plainBuffer = makeImpulse (1.0);
        auto shimmerBuffer = makeImpulse (1.0);

        processAll (plain, plainBuffer);
        processAll (shimmering, shimmerBuffer);

        check (peakDifference (plainBuffer, shimmerBuffer) > 1.0e-5,
               "shimmer changes the reverb tail");
        check (allFinite (shimmerBuffer) && peak (shimmerBuffer) < 4.0f,
               "the shimmer tail stays finite and bounded");
    }

    //==========================================================================
    // Worst case: maximum decay and shimmer driven by loud noise must not
    // run away when the input stops.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::predelay, 0.0f);
        setParameterValue (processor, ParamIDs::decay, 20.0f);
        setParameterValue (processor, ParamIDs::damping, 0.0f);
        setParameterValue (processor, ParamIDs::shimmer, 100.0f);
        prepare (processor);

        auto buffer = makeNoise (4.0, 0.8f);

        // Silence the second half so any regeneration is the loop's own doing.
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            buffer.clear (channel, buffer.getNumSamples() / 2,
                          buffer.getNumSamples() / 2);

        processAll (processor, buffer);

        check (allFinite (buffer), "maximum shimmer and decay stay finite");
        check (peak (buffer) < 16.0f, "the shimmer feedback loop stays bounded");
    }

    //==========================================================================
    // Mono is a supported layout and processes without reading out of bounds.
    {
        MyFirstShimmerReverbAudioProcessor processor;
        setParameterValue (processor, ParamIDs::mix, 100.0f);
        setParameterValue (processor, ParamIDs::shimmer, 50.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) (sampleRate * 0.5));
        buffer.clear();
        buffer.setSample (0, 0, 1.0f);

        processAll (processor, buffer);

        check (allFinite (buffer) && peak (buffer) > 1.0e-6f,
               "mono input produces a finite reverb tail");
        check (processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono())),
               "mono in / mono out is supported");
        check (! processor.isBusesLayoutSupported (
                   makeLayout (juce::AudioChannelSet::stereo(), juce::AudioChannelSet::mono())),
               "mismatched channel counts are rejected");
    }

    return report();
}
