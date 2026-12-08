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
    constexpr int latency = waives::spectral::SpectralCompressor::getLatencySamples();

    void setParameterValue (MyFirstSpectralCompressorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstSpectralCompressorAudioProcessor& processor, int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void processAll (MyFirstSpectralCompressorAudioProcessor& processor,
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
        MyFirstSpectralCompressorAudioProcessor processor;
        prepare (processor);

        check (processor.getLatencySamples() == latency,
               "reports one FFT frame of latency");
        check (latency == 1024,
               "latency is the 1024-sample FFT frame");
    }

    //==========================================================================
    // Silence in, silence out (after the latency).
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) sampleRate);
        buffer.clear();
        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence stays silent");
    }

    //==========================================================================
    // A signal below the threshold is reconstructed transparently.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, 0.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.6, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;
        const auto inputDb = rmsDb (reference, 0, start, length);
        const auto outputDb = rmsDb (buffer, 0, start, length);

        check (std::abs (inputDb - outputDb) < 0.2,
               "below threshold the level is unchanged");
        check (std::isfinite (buffer.getSample (0, buffer.getNumSamples() - 1)),
               "transparent path produces finite samples");
    }

    //==========================================================================
    // A loud tone above the threshold is pulled down, and the meter reports it.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        setParameterValue (processor, ParamIDs::ratio, 4.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 50.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.8, 1.0f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;
        const auto inputDb = rmsDb (reference, 0, start, length);
        const auto outputDb = rmsDb (buffer, 0, start, length);

        check (outputDb < inputDb - 10.0,
               "a tone above the threshold is reduced by more than 10 dB");
        check (processor.getGainReductionDb() > 6.0f,
               "gain reduction meter follows the compression");
        check (std::isfinite (buffer.getSample (0, buffer.getNumSamples() - 1)),
               "compressed path produces finite samples");
    }

    //==========================================================================
    // Ratio 1:1 must not compress even with a low threshold.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -60.0f);
        setParameterValue (processor, ParamIDs::ratio, 1.0f);
        prepare (processor);

        auto buffer = makeSine (1000.0, 0.6, 0.5f);
        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = steadyStart (buffer);
        const auto length = buffer.getNumSamples() - start;

        check (std::abs (rmsDb (reference, 0, start, length)
                         - rmsDb (buffer, 0, start, length)) < 0.2,
               "ratio 1:1 is transparent");
    }

    //==========================================================================
    // Mix 0 % is the delayed dry signal, bit for bit.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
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
        MyFirstSpectralCompressorAudioProcessor processor;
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
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::bypass, 0.0f);
        prepare (processor);

        auto buffer = makeSine (440.0, 0.8, 0.5f);
        const auto reference = delayedCopy (buffer, latency);
        processAll (processor, buffer, true);

        check (matchesFrom (buffer, reference, steadyStart (buffer)),
               "host bypass equals the delayed dry signal");
    }

    //==========================================================================
    // Mono layout works and stays finite.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -30.0f);
        prepare (processor, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 500.0, sampleRate);
        processAll (processor, buffer);

        check (std::isfinite (buffer.getSample (0, buffer.getNumSamples() - 1)),
               "mono processing stays finite");
    }

    //==========================================================================
    // Extreme settings must not produce NaN or infinity.
    {
        MyFirstSpectralCompressorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::threshold, -80.0f);
        setParameterValue (processor, ParamIDs::ratio, 20.0f);
        setParameterValue (processor, ParamIDs::attack, 1.0f);
        setParameterValue (processor, ParamIDs::release, 10.0f);
        prepare (processor);

        auto buffer = makeSine (100.0, 0.5, 1.0f);
        processAll (processor, buffer);

        auto finite = true;

        for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                finite = finite && std::isfinite (buffer.getSample (channel, i));

        check (finite, "extreme settings stay finite");
    }

    return report();
}
