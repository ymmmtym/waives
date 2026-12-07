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

    void setParameterValue (MyFirstPhaseRotatorAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstPhaseRotatorAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstPhaseRotatorAudioProcessor& processor,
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

    // Steady-state gain applied to a sine, measured over the second half so the
    // filter start-up does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    struct Settings
    {
        float cornerHz = 1000.0f;
        float blendPercent = 100.0f;
    };

    double measureGain (double toneHz, const Settings& settings, double rate = sampleRate)
    {
        MyFirstPhaseRotatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, settings.cornerHz);
        setParameterValue (processor, ParamIDs::blend, settings.blendPercent);

        prepare (processor, rate);

        auto buffer = makeSine (toneHz, 0.5, 0.25f, rate);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }

    // Phase of the output relative to the input, in radians, from the in-phase
    // and quadrature correlations over the steady-state half of the buffer.
    double measurePhase (double toneHz, const Settings& settings, double rate = sampleRate,
                         int channels = 2)
    {
        MyFirstPhaseRotatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, settings.cornerHz);
        setParameterValue (processor, ParamIDs::blend, settings.blendPercent);

        prepare (processor, rate, channels);

        juce::AudioBuffer<float> buffer (channels, (int) (rate * 0.5));
        fillWithSine (buffer, toneHz, rate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;
        processAll (processor, buffer);

        const auto start = buffer.getNumSamples() / 2;
        const auto length = buffer.getNumSamples() - start;
        const auto increment = 2.0 * juce::MathConstants<double>::pi * toneHz / rate;

        double inPhase = 0.0;
        double quadrature = 0.0;

        for (int i = 0; i < length; ++i)
        {
            const auto angle = increment * (double) (start + i);
            const auto output = (double) buffer.getSample (0, start + i);

            inPhase += output * std::sin (angle);
            quadrature += output * std::cos (angle);
        }

        return std::atan2 (quadrature, inPhase);
    }
}

int main()
{
    //==========================================================================
    // A pure all-pass changes phase only: the magnitude stays at 0 dB.
    {
        Settings settings;

        const auto low  = measureGain (100.0, settings);
        const auto mid  = measureGain (1000.0, settings);
        const auto high = measureGain (10000.0, settings);

        check (std::abs (low) < 0.02, "100 Hz passes at unity gain");
        check (std::abs (mid) < 0.02, "1 kHz passes at unity gain");
        check (std::abs (high) < 0.02, "10 kHz passes at unity gain");
    }

    //==========================================================================
    // The corner frequency is where the rotation reaches 180 degrees.
    {
        Settings settings;
        settings.cornerHz = 1000.0f;

        const auto phase = measurePhase (1000.0, settings);
        check (std::abs (std::abs (phase) - juce::MathConstants<double>::pi) < 0.15,
               "the all-pass rotates 1 kHz by 180 degrees at the corner");
    }

    //==========================================================================
    // Away from the corner the rotation fades out at both ends.
    {
        Settings settings;
        settings.cornerHz = 1000.0f;

        const auto below = measurePhase (100.0, settings);
        check (std::abs (below) < 0.5, "below the corner the rotation approaches 0 degrees");

        const auto above = measurePhase (10000.0, settings);
        const auto wrapped = std::remainder (above, 2.0 * juce::MathConstants<double>::pi);
        check (std::abs (wrapped) < 0.5, "above the corner the rotation approaches 360 degrees");
    }

    //==========================================================================
    // Blend is a dry/rotated crossfade: 50 % at the corner cancels the tone
    // because the all-pass output is exactly inverted there.
    {
        Settings settings;
        settings.cornerHz = 1000.0f;
        settings.blendPercent = 50.0f;

        const auto gain = measureGain (1000.0, settings);
        check (gain < -40.0, "50 % blend cancels the tone at the corner");
    }

    //==========================================================================
    // 0 % blend is an exact pass-through.
    {
        Settings settings;
        settings.cornerHz = 500.0f;
        settings.blendPercent = 0.0f;

        MyFirstPhaseRotatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, settings.cornerHz);
        setParameterValue (processor, ParamIDs::blend, settings.blendPercent);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.3f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 % blend is a bit-exact pass-through");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstPhaseRotatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 500.0f);
        setParameterValue (processor, ParamIDs::blend, 100.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (500.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (500.0, 0.5, 0.2f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() passes the signal through");
    }

    //==========================================================================
    // Silence stays silent and finite.
    {
        MyFirstPhaseRotatorAudioProcessor processor;
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);
        setParameterValue (processor, ParamIDs::blend, 100.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Mono input is rotated too.
    {
        Settings settings;
        settings.cornerHz = 1000.0f;

        const auto phase = measurePhase (1000.0, settings, sampleRate, 1);
        check (std::abs (std::abs (phase) - juce::MathConstants<double>::pi) < 0.15,
               "mono input is rotated by 180 degrees at the corner");
    }

    //==========================================================================
    // The corner follows the session sample rate.
    {
        Settings settings;
        settings.cornerHz = 1000.0f;

        const auto phase = measurePhase (1000.0, settings, 96000.0);
        check (std::abs (std::abs (phase) - juce::MathConstants<double>::pi) < 0.15,
               "the corner is still 180 degrees at 96 kHz");
    }

    return report();
}
