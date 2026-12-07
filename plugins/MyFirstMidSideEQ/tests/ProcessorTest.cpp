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

    void setParameterValue (MyFirstMidSideEQAudioProcessor& processor,
                            const char* parameterID,
                            float realValue)
    {
        auto* parameter = processor.getValueTreeState().getParameter (parameterID);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (realValue));
    }

    void prepare (MyFirstMidSideEQAudioProcessor& processor, double rate = sampleRate,
                  int channels = 2)
    {
        processor.setPlayConfigDetails (channels, channels, rate, blockSize);
        processor.prepareToPlay (rate, blockSize);
    }

    void processAll (MyFirstMidSideEQAudioProcessor& processor,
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

    // L = sine, R = -sine is pure side content: the mid signal is zero.
    juce::AudioBuffer<float> makeSideSine (double frequency, double seconds, float amplitude,
                                           double rate = sampleRate)
    {
        auto buffer = makeSine (frequency, seconds, amplitude, rate);
        buffer.applyGain (1, 0, buffer.getNumSamples(), -1.0f);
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

    void setFlat (MyFirstMidSideEQAudioProcessor& processor)
    {
        for (const auto* id : { ParamIDs::midLowGain, ParamIDs::midHighGain,
                                ParamIDs::sideLowGain, ParamIDs::sideHighGain,
                                ParamIDs::output })
            setParameterValue (processor, id, 0.0f);
    }

    double measureMidGainDb (float gain, float corner, double frequency, bool highBand)
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, highBand ? ParamIDs::midHighGain : ParamIDs::midLowGain, gain);
        setParameterValue (processor, highBand ? ParamIDs::midHighFreq : ParamIDs::midLowFreq, corner);

        prepare (processor);

        auto buffer = makeSine (frequency, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }

    double measureSideGainDb (float gain, float corner, double frequency, bool highBand)
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, highBand ? ParamIDs::sideHighGain : ParamIDs::sideLowGain, gain);
        setParameterValue (processor, highBand ? ParamIDs::sideHighFreq : ParamIDs::sideLowFreq, corner);

        prepare (processor);

        auto buffer = makeSideSine (frequency, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        return gainDb (reference, buffer, 0);
    }
}

int main()
{
    //==========================================================================
    // Every gain at 0 dB is exactly identity, encode and decode included.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::bypass, 0.0f);

        prepare (processor);

        auto buffer = makeSine (1000.0, 0.5, 0.5f);
        buffer.setSample (1, 0, 0.3f);   // make the channels differ, i.e. real side content
        const auto reference = buffer;

        processAll (processor, buffer);

        check (buffersMatch (buffer, reference), "a flat EQ is a bit-exact pass-through");
    }

    //==========================================================================
    // The mid low shelf lifts the mono content and nothing else.
    {
        const auto gain = measureMidGainDb (6.0f, 300.0f, 60.0, false);

        check (gain > 4.5 && gain < 7.0, "mid low +6 dB lifts 60 Hz by about 6 dB");

        // The same boost must not touch pure side content.
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midLowGain, 6.0f);
        setParameterValue (processor, ParamIDs::midLowFreq, 300.0f);

        prepare (processor);

        auto buffer = makeSideSine (60.0, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (std::abs (gainDb (reference, buffer, 0)) < 0.01,
               "the mid low shelf leaves side content untouched");
    }

    //==========================================================================
    // The side high shelf lifts the stereo difference and nothing else.
    {
        const auto gain = measureSideGainDb (6.0f, 6000.0f, 16000.0, true);

        check (gain > 4.5 && gain < 7.0, "side high +6 dB lifts 16 kHz by about 6 dB");

        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::sideHighGain, 6.0f);
        setParameterValue (processor, ParamIDs::sideHighFreq, 6000.0f);

        prepare (processor);

        auto buffer = makeSine (16000.0, 0.5, 0.25f);
        const auto reference = buffer;

        processAll (processor, buffer);

        check (std::abs (gainDb (reference, buffer, 0)) < 0.01,
               "the side high shelf leaves mid content untouched");
    }

    //==========================================================================
    // Cuts move the other way on both sides.
    {
        const auto midCut = measureMidGainDb (-6.0f, 300.0f, 60.0, false);
        const auto sideCut = measureSideGainDb (-6.0f, 6000.0f, 16000.0, true);

        check (midCut < -4.5 && midCut > -7.0, "mid low -6 dB cuts 60 Hz by about 6 dB");
        check (sideCut < -4.5 && sideCut > -7.0, "side high -6 dB cuts 16 kHz by about 6 dB");
    }

    //==========================================================================
    // The corner frequency decides which side of the tone is lifted.
    {
        const auto below = measureSideGainDb (12.0f, 800.0f, 100.0, false);
        const auto above = measureSideGainDb (12.0f, 800.0f, 4000.0, false);

        check (below > 9.0, "an 800 Hz side low shelf lifts 100 Hz");
        check (above < 1.0, "and leaves 4 kHz alone");
    }

    //==========================================================================
    // The output trim applies after the decode.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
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
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midLowGain, 12.0f);
        setParameterValue (processor, ParamIDs::sideHighGain, 12.0f);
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
        MyFirstMidSideEQAudioProcessor processor;
        setParameterValue (processor, ParamIDs::midHighGain, 15.0f);
        setParameterValue (processor, ParamIDs::sideLowGain, 15.0f);
        setParameterValue (processor, ParamIDs::output, 12.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, (int) (sampleRate * 0.2));
        buffer.clear();

        processAll (processor, buffer);

        check (rmsDb (buffer, 0, 0, buffer.getNumSamples()) <= -120.0
                   && rmsDb (buffer, 1, 0, buffer.getNumSamples()) <= -120.0,
               "silence in stays silent out");
    }

    //==========================================================================
    // Mono is supported: there is no side signal, so only the mid chain runs.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midHighGain, 6.0f);
        setParameterValue (processor, ParamIDs::midHighFreq, 6000.0f);

        prepare (processor, sampleRate, 1);

        juce::AudioBuffer<float> buffer (1, (int) sampleRate);
        fillWithSine (buffer, 16000.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 4.5 && gain < 7.0, "mono input goes through the mid shelf");
    }

    //==========================================================================
    // The shelves follow the session sample rate.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::sideHighGain, 6.0f);
        setParameterValue (processor, ParamIDs::sideHighFreq, 6000.0f);

        prepare (processor, 96000.0);

        auto buffer = makeSideSine (16000.0, 0.5, 0.25f, 96000.0);
        const auto reference = buffer;

        processAll (processor, buffer);

        const auto gain = gainDb (reference, buffer, 0);

        check (gain > 4.5 && gain < 7.0, "the side shelf is the same at 96 kHz");
    }

    //==========================================================================
    // A block longer than the prepared block size is still processed.
    {
        MyFirstMidSideEQAudioProcessor processor;
        setFlat (processor);
        setParameterValue (processor, ParamIDs::midLowGain, 6.0f);
        setParameterValue (processor, ParamIDs::midLowFreq, 300.0f);

        prepare (processor);

        juce::AudioBuffer<float> buffer (2, blockSize * 4);
        fillWithSine (buffer, 60.0, sampleRate);
        buffer.applyGain (0.25f);

        const auto reference = buffer;
        juce::MidiBuffer midi;

        processor.processBlock (buffer, midi);

        check (gainDb (reference, buffer, 0) > 4.5,
               "a block four times the prepared size is processed");
    }

    return report();
}
