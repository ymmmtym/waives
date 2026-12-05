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

    void setParameterValue (MyFirstTiltEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstTiltEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstTiltEQAudioProcessor& processor,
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
    // smoothing at the start of the buffer does not count.
    double gainDb (const juce::AudioBuffer<float>& reference,
                   const juce::AudioBuffer<float>& processed, int channel)
    {
        const auto start = reference.getNumSamples() / 2;
        const auto length = reference.getNumSamples() - start;

        return rmsDb (processed, channel, start, length) - rmsDb (reference, channel, start, length);
    }

    double measureGainDb (float tilt, float pivot, double frequency)
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, tilt);
        setParameterValue (processor, ParamIDs::frequency, pivot);
        setParameterValue (processor, ParamIDs::output, 0.0f);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // A 0 dB tilt is exactly identity, both shelves included.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 0.0f);
        setParameterValue (processor, ParamIDs::frequency, 700.0f);
        setParameterValue (processor, ParamIDs::output, 0.0f);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "0 dB tilt is a bit-exact pass-through");
    }

    //==========================================================================
    // A positive tilt lifts the top and drops the bottom.
    {
        const auto low  = measureGainDb (6.0f, 1000.0f, 100.0);
        const auto high = measureGainDb (6.0f, 1000.0f, 10000.0);

        check (high > 4.5 && high < 7.0, "+6 dB tilt lifts 10 kHz by about 6 dB");
        check (low < -4.5 && low > -7.0, "+6 dB tilt drops 100 Hz by about 6 dB");
        check (high - low > 9.0, "the tilt spans both ends of the spectrum");
    }

    //==========================================================================
    // A negative tilt is the mirror image.
    {
        const auto low  = measureGainDb (-6.0f, 1000.0f, 100.0);
        const auto high = measureGainDb (-6.0f, 1000.0f, 10000.0);

        check (high < -4.5 && high > -7.0, "-6 dB tilt drops 10 kHz by about 6 dB");
        check (low > 4.5 && low < 7.0, "-6 dB tilt lifts 100 Hz by about 6 dB");
    }

    //==========================================================================
    // The pivot frequency decides which side of a fixed tone is boosted.
    {
        const auto lowPivot  = measureGainDb (12.0f, 300.0f, 1000.0);
        const auto highPivot = measureGainDb (12.0f, 3000.0f, 1000.0);

        check (lowPivot > 2.0, "with a 300 Hz pivot the 1 kHz tone is above the hinge");
        check (highPivot < -2.0, "with a 3 kHz pivot the same tone is below the hinge");
        check (lowPivot - highPivot > 5.0, "the pivot moves the hinge across the tone");
    }

    //==========================================================================
    // The output trim is independent of the tilt.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 0.0f);
        setParameterValue (processor, ParamIDs::frequency, 700.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.1f);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 5.9 && gain < 6.1, "output +6 dB adds exactly 6 dB");
    }

    //==========================================================================
    // Both bypass routes pass the signal through untouched.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 9.0f);
        setParameterValue (processor, ParamIDs::frequency, 700.0f);
        setParameterValue (processor, ParamIDs::output, 6.0f);
        setParameterValue (processor, ParamIDs::bypass, 1.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.2f);
        const auto reference = buffer;

        processAll (processor, buffer);
        check (buffersMatch (buffer, reference), "the bypass parameter passes the signal through");

        auto hostBuffer = makeSine (1000.0, 0.5, 0.2f);
        const auto hostReference = hostBuffer;

        processAll (processor, hostBuffer, true);
        check (buffersMatch (hostBuffer, hostReference),
               "processBlockBypassed() passes the signal through");
    }

    //==========================================================================
    // Silence stays silent and finite.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 12.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Mono is supported.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 6.0f);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 10000.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 4.5, "mono input is tilted");
    }

    //==========================================================================
    // The shelves follow the session sample rate.
    {
        MyFirstTiltEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::tilt, 6.0f);
        setParameterValue (processor, ParamIDs::frequency, 1000.0f);

        prepare (processor, 96000.0);

        auto buffer = makeSine (10000.0, 0.5, 0.25f, 96000.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 4.5 && gain < 7.0, "the tilt is the same at 96 kHz");
    }

    return report();
}
