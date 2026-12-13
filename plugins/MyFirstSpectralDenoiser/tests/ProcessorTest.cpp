// Headless test driver: instantiates the real AudioProcessor and runs the same
// processBlock() the plugin uses, without a host or an audio device.

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestUtilities.h"

#include <cmath>
#include <memory>
#include <random>

using namespace waives::test;

namespace
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 512;
    constexpr int latency = waives::spectral::SpectralDenoiser::getLatencySamples();

    void setParameterValue (MyFirstSpectralDenoiserAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpectralDenoiserAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpectralDenoiserAudioProcessor& processor,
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

    juce::AudioBuffer<float> makeSine (double frequency, double seconds, float amplitude)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        fillWithSine (buffer, frequency, sampleRate);
        buffer.applyGain (amplitude);
        return buffer;
    }

    // Reproducible white noise so a level check cannot drift between runs.
    juce::AudioBuffer<float> makeNoise (double seconds, float amplitude, unsigned seed)
    {
        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * seconds));
        std::mt19937 engine (seed);
        std::uniform_real_distribution<float> distribution (-1.0f, 1.0f);

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
        {
            auto* samples = buffer.getWritePointer (channel);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                samples[i] = amplitude * distribution (engine);
        }

        return buffer;
    }

    void learnProfile (MyFirstSpectralDenoiserAudioProcessor& processor,
                       const juce::AudioBuffer<float>& noise)
    {
        setParameterValue (processor, ParamIDs::learn, 1.0f);

        auto buffer = noise;
        processAll (processor, buffer);

        setParameterValue (processor, ParamIDs::learn, 0.0f);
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

    juce::AudioBuffer<float> delayedCopy (const juce::AudioBuffer<float>& input, int delay)
    {
        juce::AudioBuffer<float> delayed (input.getNumChannels(), input.getNumSamples());
        delayed.clear();

        for (int channel = 0; channel < input.getNumChannels(); ++channel)
            for (int i = delay; i < input.getNumSamples(); ++i)
                delayed.setSample (channel, i, input.getSample (channel, i - delay));

        return delayed;
    }

    bool matchesFrom (const juce::AudioBuffer<float>& a,
                      const juce::AudioBuffer<float>& b,
                      int start,
                      float tolerance = 1.0e-6f)
    {
        for (int channel = 0; channel < a.getNumChannels(); ++channel)
        {
            const auto* left  = a.getReadPointer (channel);
            const auto* right = b.getReadPointer (channel);

            for (int i = start; i < a.getNumSamples(); ++i)
            {
                if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                    return false;

                if (std::abs (left[i] - right[i]) > tolerance)
                    return false;
            }
        }

        return true;
    }

    int steadyStart (const juce::AudioBuffer<float>& buffer)
    {
        return juce::jmin (buffer.getNumSamples() - 1, latency + (int) (0.2 * sampleRate));
    }
}

int main()
{
    //==========================================================================
    // One frame of latency is reported so the host can compensate.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == latency,
               "reports one FFT frame of latency");
        check (latency == 1024,
               "latency is the 1024-sample FFT frame");
    }

    //==========================================================================
    // An impulse comes out exactly one frame later.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        buffer.setSample (0, 5000, 1.0f);
        buffer.setSample (1, 5000, 1.0f);
        processAll (processor, buffer);

        auto peak = 0;
        auto peakValue = 0.0f;

        for (int i = 4000; i < buffer.getNumSamples(); ++i)
        {
            const auto value = std::abs (buffer.getSample (0, i));

            if (value > peakValue)
            {
                peakValue = value;
                peak = i;
            }
        }

        check (std::abs (peak - (5000 + latency)) <= 2,
               "an impulse is delayed by exactly the reported latency");
        check (peakValue > 0.5f,
               "the denoiser passes the impulse through at full level");
    }

    //==========================================================================
    // Silence in, silence out (after the latency).
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence stays silent");
    }

    //==========================================================================
    // Without a learned profile nothing is subtracted.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        auto buffer = makeNoise (1.0, 0.05f, 7u);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;

        check (! processor.hasNoiseProfile(), "a fresh instance has no profile");
        check (std::abs (rmsDb (reference, 0, start, length)
                         - rmsDb (buffer, 0, start, length)) < 0.5,
               "without a profile the signal is left alone");
    }

    //==========================================================================
    // While learning, the signal is also left alone so the noise stays audible.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::learn, 1.0f);
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        auto buffer = makeNoise (1.0, 0.05f, 11u);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (rmsDb (reference, 0, start, length)
                         - rmsDb (buffer, 0, start, length)) < 0.5,
               "learning does not change the level");
        check (processor.hasNoiseProfile(), "learning fills the profile");
    }

    //==========================================================================
    // A learned noise floor is suppressed.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::smoothing, 60.0f);
        prepare (processor);

        learnProfile (processor, makeNoise (1.5, 0.05f, 3u));

        auto buffer = makeNoise (1.5, 0.05f, 5u);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;
        const auto inputDb = rmsDb (reference, 0, start, length);
        const auto outputDb = rmsDb (buffer, 0, start, length);

        check (outputDb < inputDb - 6.0,
               "a learned stationary noise floor drops by more than 6 dB");
        check (processor.getAttenuationDb() > 3.0f,
               "the attenuation meter follows the suppression");
        check (std::isfinite (buffer.getSample (0, buffer.getNumSamples() - 1)),
               "the suppressed signal stays finite");
    }

    //==========================================================================
    // A tone on top of a learned noise floor keeps its level.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        learnProfile (processor, makeNoise (1.5, 0.05f, 13u));

        auto buffer = makeSine (1000.0, 1.5, 0.3f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;
        const auto inputDb = rmsDb (reference, 0, start, length);
        const auto outputDb = rmsDb (buffer, 0, start, length);

        check (std::abs (inputDb - outputDb) < 1.0,
               "a tone above the noise floor is preserved within 1 dB");
    }

    //==========================================================================
    // Amount 0 % is a transparent reconstruction.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 0.0f);
        prepare (processor);

        learnProfile (processor, makeNoise (1.0, 0.05f, 17u));

        auto buffer = makeSine (440.0, 1.0, 0.5f);
        const auto reference = delayedCopy (buffer, latency);
        processAll (processor, buffer);

        check (matchesFrom (buffer, reference, steadyStart (buffer), 2.0e-3f),
               "amount 0 % is the delayed dry signal");
    }

    //==========================================================================
    // Mix 0 % is the delayed dry signal, bit for bit.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::mix, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.8, 0.5f);
        const auto reference = delayedCopy (buffer, latency);
        processAll (processor, buffer);

        check (matchesFrom (buffer, reference, steadyStart (buffer)),
               "mix 0 % equals the delayed dry signal");
    }

    //==========================================================================
    // The parameter bypass is also a delayed dry passthrough.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 1.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.8, 0.5f);
        const auto reference = delayedCopy (buffer, latency);
        processAll (processor, buffer);

        check (matchesFrom (buffer, reference, steadyStart (buffer)),
               "parameter bypass equals the delayed dry signal");
    }

    //==========================================================================
    // Host bypass goes through processBlockBypassed() and lands in the same place.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.8, 0.5f);
        const auto reference = delayedCopy (buffer, latency);
        processAll (processor, buffer, true);

        check (matchesFrom (buffer, reference, steadyStart (buffer)),
               "host bypass equals the delayed dry signal");
    }

    //==========================================================================
    // A reset forgets the profile and stops subtracting.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor);

        learnProfile (processor, makeNoise (1.0, 0.05f, 19u));
        check (processor.hasNoiseProfile(), "profile exists before the reset");

        processor.requestProfileReset();

        auto buffer = makeNoise (1.0, 0.05f, 23u);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;

        check (! processor.hasNoiseProfile(), "the reset clears the profile");
        check (std::abs (rmsDb (reference, 0, start, length)
                         - rmsDb (buffer, 0, start, length)) < 0.5,
               "after the reset the signal is left alone");
    }

    //==========================================================================
    // Mono layout works and stays finite.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> noise (1, (int) (sampleRate * 1.0));
        std::mt19937 engine (29u);
        std::uniform_real_distribution<float> distribution (-1.0f, 1.0f);

        for (int i = 0; i < noise.getNumSamples(); ++i)
            noise.setSample (0, i, 0.05f * distribution (engine));

        setParameterValue (processor, ParamIDs::learn, 1.0f);
        auto training = noise;
        processAll (processor, training);
        setParameterValue (processor, ParamIDs::learn, 0.0f);

        auto buffer = noise;
        processAll (processor, buffer);

        check (std::isfinite (buffer.getSample (0, buffer.getNumSamples() - 1)),
               "mono processing stays finite");
    }

    //==========================================================================
    // Extreme settings must not produce NaN or infinity.
    {
        MyFirstSpectralDenoiserAudioProcessor processor;
        setParameterValue (processor, ParamIDs::amount, 100.0f);
        setParameterValue (processor, ParamIDs::sensitivity, 18.0f);
        setParameterValue (processor, ParamIDs::smoothing, 100.0f);
        prepare (processor);

        learnProfile (processor, makeNoise (0.5, 0.9f, 31u));

        auto buffer = makeNoise (0.5, 0.9f, 37u);
        processAll (processor, buffer);

        auto finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "extreme settings stay finite");
    }

    return report();
}
